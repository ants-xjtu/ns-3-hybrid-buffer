/*
 * Copyright (c) 2022 Xi'an Jiaotong University
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Authors: Shunlei Yang <yxlzqmysl0405@stu.xjtu.edu.cn>
 */

#include "off-chip-buffer.h"

#include "switch-mmu.h"

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/point-to-point-reorder-net-device.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"


#include <algorithm>

//using namespace Ramulator;

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("OffChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OffChipBuffer);

OffChipBuffer::Stats::Stats()
    : nTotalDramStoredPackets(0),
      nTotalWcacheStoredPackets(0)
{
}

TypeId
OffChipBuffer::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OffChipBuffer")
            .SetParent<Object>()
            .SetGroupName("Network")
            .AddConstructor<OffChipBuffer>()
            .AddAttribute(
                "WcacheSize",
                "The Write-in Cache Buffer Size",
                // I don't why, but without static_cast, there will be linking error
                UintegerValue(static_cast<uint64_t>(DEFAULT_WCACHE_SIZE)),
                MakeUintegerAccessor(&OffChipBuffer::SetWcacheSize, &OffChipBuffer::GetWcacheSize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "DramSize",
                "The DRAM Size",
                // I don't why, but without static_cast, there will be linking error
                UintegerValue(static_cast<uint64_t>(DEFAULT_OFFCHIPBUFER_SIZE)),
                MakeUintegerAccessor(&OffChipBuffer::SetDramSize, &OffChipBuffer::GetDramSize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute("ChannelDelay",
                          "The delay from the switching chip to the channel of the off chip buffer",
                          TimeValue(NanoSeconds(0)),
                          MakeTimeAccessor(&OffChipBuffer::m_channelDelay),
                          MakeTimeChecker())
            // R-R Conflict
            .AddAttribute("TimeIntervalBetweenConflictReadRequest",
                          "The time interval between two Bank Conflict Packet Read Request.",
                          TimeValue(NanoSeconds(20)),   // 50
                          MakeTimeAccessor(&OffChipBuffer::m_tInterBankCxReadReqGap),
                          MakeTimeChecker())
            // W-R Conflict Time
            .AddAttribute("TimeInterBetweenWRRequest",
                          "The time to wait between Packet Write and Packet Read Request.",
                          TimeValue(NanoSeconds(10)),   // 15
                          MakeTimeAccessor(&OffChipBuffer::m_tInterWRReqGap),
                          MakeTimeChecker())
            // R-W Conflict Time
            .AddAttribute("TimeIntervalBetweenRWRequest",
                          "The time to wait between Packet Read and Packet Write Request.",
                          TimeValue(NanoSeconds(10)),   // 20
                          MakeTimeAccessor(&OffChipBuffer::m_tInterRWReqGap),
                          MakeTimeChecker())
            // Probility of R-R Conflict
            .AddAttribute("ProbOfBankCxReadReq",
                          "The Probility of Bank Conflict Between two Read Request.",
                          DoubleValue(0.005),
                          MakeDoubleAccessor(&OffChipBuffer::m_probOfBankCxReadReqs),
                          MakeDoubleChecker<double>(0, 1))
            .AddAttribute("HbmBitWidth",
                          "The HBM BitWidth",
                          UintegerValue(static_cast<uint64_t>(DEFAULT_HBM_BITWIDTH)),
                          MakeUintegerAccessor(&OffChipBuffer::m_dramBitWidth),
                          MakeUintegerChecker<uint64_t>())
            .AddAttribute("HbmBurstLength",
                          "The data Length of one Burst Mode HBM W/R op.",
                          UintegerValue(static_cast<uint64_t>(DEFAULT_HBM_BURST_LENGTH)),
                          MakeUintegerAccessor(&OffChipBuffer::m_dramBurstLength),
                          MakeUintegerChecker<uint64_t>())
            .AddAttribute("HbmBusFrequency",
                          "The HBM working Data Bus Frequency.",
                          UintegerValue(static_cast<uint64_t>(DEFAULT_HBM_BUS_FREQUENCY)),
                          MakeUintegerAccessor(&OffChipBuffer::m_dramBusFrequency),
                          MakeUintegerChecker<uint64_t>())
            .AddAttribute("HbmAtomicOpLength",
                          "The HBM Atomic Operation Length.",
                          UintegerValue(static_cast<uint64_t>(DEFAULT_HBM_ATOMIC_LENGTH)),
                          MakeUintegerAccessor(&OffChipBuffer::m_dramAtomicOpLength),
                          MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "ArbitrationAlgorithm",
                "The HBM W/R Arbitration Algorithm.",
                EnumValue(OffChipBuffer::ArbAlgorithm(CLASSICALWRR)),
                MakeEnumAccessor(&OffChipBuffer::SetArbAlgorithm, &OffChipBuffer::GetArbAlgorithm),
                MakeEnumChecker(OffChipBuffer::INTERLEAVEDWRR,
                                "InterleavedWrr",
                                OffChipBuffer::CLASSICALWRR,
                                "ClassicalWrr"))
            .AddAttribute("WRRWriteWeight",
                          "The WRR Algorithm Write Weight.",
                          UintegerValue(20),
                          MakeUintegerAccessor(&OffChipBuffer::m_wrrWWeight),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("WRRReadWeight",
                          "The WRR Algorithm Read Weight.",
                          UintegerValue(30),
                          MakeUintegerAccessor(&OffChipBuffer::m_wrrRWeight),
                          MakeUintegerChecker<uint32_t>())

            //
            // Trace Source
            //
            .AddTraceSource("DramReadStart",
                            "A packet is to be read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramReadStart),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramWriteStart",
                            "A packet is to be written into the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramWriteStart),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramReadComplete",
                            "A packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramReadComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramWriteComplete",
                            "A packet has been written into the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramWriteComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("WCacheReadComplete",
                            "A part of Packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheReadComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("WCacheWriteComplete",
                            "A part of Packet has been written from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheWriteComplete),
                            "ns3::Packet::TracedCallback")                            

        ;

    return tid;
}

OffChipBuffer::OffChipBuffer()
    : m_wrrQueIndex(0),
      m_interleavedWrrRoundCnt(0),
      m_classicalWrrPacketCnt(0),
      m_nWrite2ReadCx(0),
      m_nRead2WriteCx(0),
      m_ntwoBankCxRead(0),
      m_ntwoBankCxWrite(0),
      m_state(IDLE),
      m_wcacheUsed(0),
      m_nWcachePackets(0),
      m_dramUsed(0),
      m_nDramPackets(0),
      m_writingPacket(nullptr),
      m_writingStopFlag(false),
      m_thresholdOfReadRequest(0),
      m_stats(),
      m_cancelWriteTime(0)
{
    NS_LOG_FUNCTION(this);

    // Clear some container
    m_writeRequestVec.clear();
    m_readRequestVec.clear();
}

OffChipBuffer::~OffChipBuffer()
{
    NS_LOG_FUNCTION(this);
}

const OffChipBuffer::Stats&
OffChipBuffer::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

void
OffChipBuffer::SetArbAlgorithm(OffChipBuffer::ArbAlgorithm alg)
{
    NS_LOG_FUNCTION(this << alg);

    m_arbAlgorithm = alg;
}

OffChipBuffer::ArbAlgorithm
OffChipBuffer::GetArbAlgorithm() const
{
    NS_LOG_FUNCTION(this);
    return m_arbAlgorithm;
}

bool
OffChipBuffer::SetMmu(Ptr<SwitchMmu> mmu)
{
    NS_LOG_FUNCTION(this << mmu);

    if (mmu == nullptr)
    {
        return false;
    }
    m_mmu = mmu;
    // Get node by object aggregation
    m_node = m_mmu->GetObject<Node>();
    return true;
}

Ptr<SwitchMmu>
OffChipBuffer::GetMmu() const
{
    NS_LOG_FUNCTION(this);
    return m_mmu;
}

bool
OffChipBuffer::SetWcacheSize(uint32_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_wcacheSize = size;

    return true;
}

uint32_t
OffChipBuffer::GetWcacheSize() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheSize;
}

/*
void
OffChipBuffer::SetDramSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_dramSize = size;
}

uint64_t
OffChipBuffer::GetDramSize() const
{
    return m_dramSize;
}
*/

void
OffChipBuffer::SetDramSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);

    m_bufferPool->SetDramSize(size);
}

uint64_t
OffChipBuffer::GetDramSize() const
{
    NS_LOG_FUNCTION(this);

    return m_bufferPool->GetDramSize();
}

void
OffChipBuffer::SetChannelDelay(Time t)
{
    NS_LOG_FUNCTION(this << t);
    m_channelDelay = t;
}

Time
OffChipBuffer::GetChannelDelay() const
{
    NS_LOG_FUNCTION(this);
    return m_channelDelay;
}

void
OffChipBuffer::Show()
{
    NS_LOG_FUNCTION(this);
    NS_LOG_DEBUG("\nOffChipBuffer Info: ");
    NS_LOG_DEBUG("\tThe Write-in Cache Size: " << m_wcacheSize);
    NS_LOG_DEBUG("\tThe DRAM Buffer Size: " << m_dramSize);

    // TODO:
    // May need some further LOG which is about ArbAlgorithm and on/off chip BM algorithm.
}

void
OffChipBuffer::ShowCounters()
{
    NS_LOG_FUNCTION(this);
    NS_LOG_DEBUG("\nOffChipBuffer Counters: ");
    NS_LOG_DEBUG("\tUsed Write-in Cache: " << m_wcacheUsed);
    NS_LOG_DEBUG("\tThe Packets num in Write-in Cache: " << m_nWcachePackets);
    NS_LOG_DEBUG("\tUsed The HBM: " << m_dramUsed);
    NS_LOG_DEBUG("\tThe Packets num in: " << m_nDramPackets);
}

OffChipBuffer::ArbResult
OffChipBuffer::DoReadWriteInterleavedWrr()
{
    NS_LOG_FUNCTION(this);

    uint32_t m = std::max(m_wrrRWeight, m_wrrWWeight);
    // Use a uint32_t to represent arbresult:
    // 0 stands for no result, 1 for PKTWRITE and 2 for PKTREAD.
    uint32_t result = 0;

    /**
     * Note:
     *
     * - If The Arbitration result lead to Write But the
     * Write Request Queue is empty, just give the chance
     * to the Read, vice versa.
     * - For this algorithm of several layers of loops,
     * due to the need to continue between breakpoints
     * of several function calls, there may be some corner
     * condition here that need to be carefully considered.
     * - The Method use here is Interleave-WRR.
     * For the example for Interleave-WRR : 3:2 W:R
     * The WRR Result will be like W-R-W-R-W. And too many W-R
     * Exachange(whether W-R or R-W) will lead to DRAM Bus Bubble
     * and low DRAM Bandwith at last which is not we want.
     * At here we set Patch size, so that the W:R 3:2, Patch Size 5
     * will be like: WWWWW(5W)-RRRRR(5R)-WWWWW(5W)-RRRRR(5R)-WWWWW(5R)
     */
    while (true)
    {
        // re-initialize
        if (m_interleavedWrrRoundCnt == m)
        {
            m_interleavedWrrRoundCnt = 0;
            m_wrrQueIndex = 0;
        }
        // main loop of WrrCnt
        while (m_interleavedWrrRoundCnt < m)
        {
            // reinitialize for Queue Index overflow.
            if (m_wrrQueIndex == 2)
            {
                m_interleavedWrrRoundCnt++;
                m_wrrQueIndex = 0;
            }
            // main loop of QueIndex.
            for (; m_wrrQueIndex < 2; m_wrrQueIndex++)
            {
                if (m_wrrQueIndex == 0 && m_writeRequestVec.size() &&
                    m_interleavedWrrRoundCnt < m_wrrWWeight)
                {
                    // return PKTWRITE
                    result = 1;
                    break;
                }
                else if (m_wrrQueIndex == 1 && m_readRequestVec.size() &&
                         m_interleavedWrrRoundCnt < m_wrrRWeight)
                {
                    // return PKTREAD
                    result = 2;
                    break;
                }
            }
            // return condition.
            if (result)
            {
                NS_LOG_DEBUG("\t\tRoundCnt: " << m_interleavedWrrRoundCnt
                                              << " Queue Index: " << m_wrrQueIndex);
                m_wrrQueIndex++;
                if (result == 1)
                {
                    NS_LOG_DEBUG("\t\tThe Wrr Result refers to be Writing next cycle!");
                    return PKTWRITE;
                }
                else if (result == 2)
                {
                    NS_LOG_DEBUG("\t\tThe Wrr Result refers to be Reading next cycle!");
                    return PKTREAD;
                }
            }
        }
    }
}

OffChipBuffer::ArbResult
OffChipBuffer::DoReadWriteClassicalWrr()
{
    NS_LOG_FUNCTION(this);
    // Use a uint32_t to represent arbresult:
    // 0 stands for no result, 1 for PKTWRITE and 2 for PKTREAD.
    uint32_t result = 0;

    /**
     * For Classical Wrr
     * Thing become much easier. For example: W:R = 3:2
     * The result will be like: W-W-W-R-R...
     *
     * The implementation method is similar to interleavedWRR.
     */
    while (true)
    {
        if (m_wrrQueIndex == 2)
        {
            m_wrrQueIndex = 0;
            m_classicalWrrPacketCnt = 0;
        }
        // main loop of QueIndex.
        for (; m_wrrQueIndex < 2; m_wrrQueIndex++)
        {
            if (m_wrrQueIndex == 0 && m_writeRequestVec.size() &&
                m_classicalWrrPacketCnt < m_wrrWWeight)
            {
                // PKTWRITE Result
                result = 1;
                break;
            }
            else if (m_wrrQueIndex == 1 && m_readRequestVec.size() &&
                     m_classicalWrrPacketCnt < m_wrrRWeight)
            {
                // PKTREAD Result
                result = 2;
                break;
            }
        }
        // return condition.
        if (result)
        {
            NS_LOG_DEBUG("\t\tPacketCount: " << m_classicalWrrPacketCnt
                                             << " Queue Index: " << m_wrrQueIndex);
            // for every round with a return, we need to add Packet Cnt up.
            m_classicalWrrPacketCnt++;
            if (result == 1)
            {
                // if the Write Deficit is up to Weight just turn to read
                // and set PacketCnt to be 0.
                if (m_classicalWrrPacketCnt >= m_wrrWWeight)
                {
                    m_classicalWrrPacketCnt = 0;
                    // The Weight of Write is done, goto write.
                    m_wrrQueIndex = 1;
                }
                NS_LOG_DEBUG("\t\tThe Wrr Result refers to be Writing next cycle!");
                return PKTWRITE;
            }
            else if (result == 2)
            {
                // if the Write Deficit is up to Weight just turn to read
                // and set PacketCnt to be 0.
                if (m_classicalWrrPacketCnt >= m_wrrRWeight)
                {
                    m_classicalWrrPacketCnt = 0;
                    // The Weight of Write is done, goto write.
                    m_wrrQueIndex = 0;
                }
                NS_LOG_DEBUG("\t\tThe Wrr Result refers to be Reading next cycle!");
                return PKTREAD;
            }
        }
    }
}

OffChipBuffer::ArbResult
OffChipBuffer::ArbitrateWR()
{
    NS_LOG_FUNCTION(this);

    // If the both Requsest Queue is empty, should not use Arbitration Algorithm.
    NS_ASSERT_MSG(m_writeRequestVec.size() || m_readRequestVec.size(),
                  "When the arbitration algorithm start, the queue should"
                  "not be empty!!!");

    /**
     * To avoid too long Read Queue lead to long Read starving, set the Threshold here.
     * if the readRequestVec is longer than Threshold we need to read it right now, to keep
     * the Output port line rate.
     */
    if (m_thresholdOfReadRequest && m_readRequestVec.size() >= m_thresholdOfReadRequest)
    {
        NS_LOG_LOGIC("Too many ReadReqs waiting, Just Return the Arb Result to be Read.");
        return PKTREAD;
    }

    /**
     * Note:
     * In order to avoid HBM overflow, if the write size of the head of the queue is larger
     * than the current DRAM capacity, we only allow DRAM read at that moment.
     * So if the WCache-Overflow ASSERT(To assert that the WCache is overflow, at function
     * 'SendWriteRequestStart') is triggered, there may be two resons:
     * 1. The data written into WCache is so fast that even if there is still space in DRAM,
     *    the Data cannot be written into Dram immediately. At this case, Wcache will over-
     *    flow very quickly. The BM should avoid this situation by take DRAM Write-in Bandwidth
     *    into its consideration.
     * 2. DRAM is full and cannot absorb anymore, but the Wcache still write in. BM should take
     *    DRAM Remain Size into PacketLocation consideration.
     */
    uint32_t psize = 0;
    if (m_writeRequestVec.size())
    {
        psize = m_writeRequestVec[0]->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
        // There is no free place in Dram for next write-in pkt.
        if (GetDramRemain() < psize)
        {
            // Can not write any more so just turn to read.
            if (m_readRequestVec.size())
            {
                NS_LOG_LOGIC("The HBM is full, so we just allow HBM Read now!");
                return PKTREAD;
            }
            else
            {
                // There is no Read request need to be satisfied, and free place in Dram
                // to write-in. OffChipBuffer cannot write or read anymore. So Just return
                // NONE, that the OffChipBuffer Should Stop.
                return NONE;
            }
        }
    }

    // TODO:
    // This is easy edition to allocate the bandwidth.
    // At this initial edition, The algorithm
    // Just set WRR and make Write : Read = 3 : 2.
    // There may be more complex edition further.
    // So we just left a frame work here.
    switch (m_arbAlgorithm)
    {
    case INTERLEAVEDWRR:
        return DoReadWriteInterleavedWrr();
    case CLASSICALWRR:
        return DoReadWriteClassicalWrr();
    default:
        return DoReadWriteInterleavedWrr();
    }
}

void
OffChipBuffer::ScheduleCycle()
{
    NS_LOG_FUNCTION(this);

    EventId id;

    /**
     * There may be a need to log the packet path.
     * So we just log something here, like packet uid.
     */
    NS_LOG_DEBUG("This cycle start at " << Simulator::Now());
    NS_ASSERT_MSG(m_state != INITIALIZING,
                  "When the Cycle Start,"
                  "The HBM Must Be Ready to W/R!!");

    m_state = BUSY;

    // There is no W/R Request need to be satisfied.
    if (!m_writeRequestVec.size() && !m_readRequestVec.size())
    {
        NS_LOG_DEBUG("\tThere is no work left anymore,"
                     "Just Stop it and Set state back to IDLE!");
        m_state = IDLE;
        return;
    }

    // W/R Arbitration and get the W/R request.
    OffChipBuffer::ArbResult result = ArbitrateWR();

    if (result == NONE)
    {
        //So just set it to be IDLE. and wait for another Request to wakt it up.
        m_state = IDLE;
        return;
    }

    Time ReqGapTime = Seconds(0);
    // The Time need to wait between two Conflict W/R req.
    if (m_lastArbResult == PKTWRITE)
    {
        /**
         * In order to increase the efficiency of data writing,
         * generally speaking, DRAM writing will use an efficient
         * address selection algorithm to avoid Bank conflicts
         * between writing. So we can just ignore Dram WW Conflict.
         */
        if (result == PKTREAD)
        {
            // W-R Conflict.
            ReqGapTime = m_tInterWRReqGap;
            m_nWrite2ReadCx++;
        }
    }
    else if (m_lastArbResult == PKTREAD)
    {
        if (result == PKTWRITE)
        {
            // R-W Conflict.
            ReqGapTime = m_tInterRWReqGap;
            m_nRead2WriteCx++;
        }
        else if (result == PKTREAD && ((double)(rand() % 100) / 100) < m_probOfBankCxReadReqs)
        {
            ReqGapTime = m_tInterBankCxReadReqGap;
            m_ntwoBankCxRead++;
        }
    }

    Time wait = Seconds(0.0);
    // Get the delta time;
    if (m_lastArbResult != NONE)
    {
        Time delta(Simulator::Now() - m_lastCycleEndTime);

        if (delta < ReqGapTime)
            wait = ReqGapTime - delta;
    }

    if (wait == Seconds(0.0))
    {
        NS_LOG_DEBUG("There is no Time Interval between two Cycle!");
    }
    else
    {
        NS_LOG_DEBUG("The WAIT between two req will be" << wait.As(Time::NS) << "!");
    }

    // Time Wait Between Two HBM operation.
    id = Simulator::Schedule(wait, &OffChipBuffer::ScheduleCycleStart, this, result);
    if (result == PKTWRITE)
        m_interWriteReqWaitEvent = id;
}

void
OffChipBuffer::ScheduleCycleStart(OffChipBuffer::ArbResult result)
{
    m_lastArbResult = result;
    Ptr<Packet> p = nullptr;
    uint32_t psize = 0;

    // After Determine the Req to satisfy, clear the Req in Queue.
    if (result == PKTWRITE)
    {
        /**
         * TODO:
         * In order to prevent conflicts in data packet scheduling
         * and DRAM writing, but also to improve the fairness between
         * the writing efficiency of different data flows.
         * We may need to select Write-in Request in random sequence,
         * but it may increase the complexity of hardware queue management.
         * So we still need to figure it out how to deal with it.
         */
        // Get and Pop a req element in front.
        int place = rand() % m_writeRequestVec.size();
        p = m_writeRequestVec[place];
        psize = p->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
        m_writingPacket = p;
        // Clear front Req in the Vec which has been selected.
        auto itr = std::find(m_writeRequestVec.begin(), m_writeRequestVec.end(), p);
        m_writeRequestVec.erase(itr);
    }
    else if (result == PKTREAD)
    {
        /**
         * In order to ensure the export line speed as much as possible,
         * we may consider that the next Arbitration result should be PKTREAD
         * in many corner cases in the arbitration logic. So that the number
         * of read operations may even be greater than the number of requests
         * that need to be fulfilled. It may lead to some problem that can not
         * be predicted.
         */
        if (m_readRequestVec.size() == 0)
        {
            ScheduleCycle();
            return;
        }

        /**
         * Note:
         * Unlike the write process, the sequence of the read process has a
         * corresponding Qdisc scheduler for each port(As for real switch maybe
         * a global scheduler for all packet scheduling). Reading in order can
         * ensure that the overall delay and performance are more stable and less shake.
         */
        // Pop a req element in front.
        p = m_readRequestVec[0];
        psize = p->GetDramStoredSize();
        // Clear front Req in the Vec which has been selected.
        auto itr = m_readRequestVec.begin();
        m_readRequestVec.erase(itr);
    }

    /**
     * Note:
     *
     * According to HW, When they select the data packet to store in the DRAM,
     * they will deliberately ensure that there is no Bank Cx between several
     * reads and writes of a packet.
     *
     * And usually the size of an Internet data packet is not so large that
     * W/R the data packet will definitely access the same Bank continuously.
     *
     * Therefore, we can directly simplify the W/R of a packet to several DRAM
     * burst lengths W/R, without considering the possible Bank Cx between them.
     */

    // Calculate How Much data a HBM op can operate.
    uint32_t burstSize = m_dramBitWidth * m_dramBurstLength;
    // Calculate How Much hbm op need to do.
    uint32_t opTimes = psize / burstSize;

    // The Packet will be split into opTimes cell to write in.
    if (psize % (burstSize) != 0)
    {
        opTimes++;
    }

    // tracing
    switch (result)
    {
    case PKTWRITE:
        m_traceDramWriteStart(p);
        break;
    case PKTREAD:
        m_traceDramReadStart(p);
        break;
    default:
        break;
    }

    NS_LOG_DEBUG("\t\tThe Arbitration Result Packet Uid: (" << p->GetUid() << ")");
    NS_LOG_DEBUG("\t\tThe HBM Burst Mode Optimes of this packet Op is " << opTimes);

    ScheduleCycleAtomic(p, result, opTimes);
}

void
OffChipBuffer::ScheduleCycleAtomic(Ptr<Packet> packet,
                                   OffChipBuffer::ArbResult result,
                                   uint64_t leftOpCnt)
{
    NS_LOG_FUNCTION(this);

    // If have done all the work or Need Stop writing.
    if (leftOpCnt == 0 || m_writingStopFlag)
    {
        // Need to stop writing.
        if (m_writingStopFlag && leftOpCnt != 0)
        {
            NS_LOG_DEBUG("The Writing is interrupted by Read!");
            NS_LOG_DEBUG("The Writing Packet Uid: (" << packet->GetUid() << ")");
            NS_LOG_DEBUG("The Op left in WCache is: " << leftOpCnt);

            m_writingStopFlag = false;
            m_writingPacket = nullptr;
        }

        ScheduleCycleComplete(packet, result);
        return;
    }

    uint32_t psize = packet->GetSize();
    uint32_t opTimes = 0;
    uint32_t opsize = 0;

    // Calculate the Opsize and optimes.
    if (result == PKTWRITE)
    {
        // First Write-in.
        if (packet->GetLocation() == Packet::WCACHE)
        {
            NS_LOG_DEBUG("\tPktWrite: ");
            NS_LOG_DEBUG("\t\tSet Packet to Status: WRITINGTOOFFCHIPBUFFER!");

            // TODO:
            packet->SetLocation(Packet::WRITINGTOOFFCHIPBUFFER);
        }

        opTimes = std::min(leftOpCnt, m_dramAtomicOpLength);
        opsize = opTimes * m_dramBitWidth * m_dramBurstLength;
        psize += SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

        opsize = std::min(opsize, psize - packet->GetDramStoredSize());

        /**
         * Note:
         * The Dram Size should be modified before the atomic Op completed,
         * so that if there is read during the writing period, the counters
         * will not be wrong.
         */
        packet->AddMmuDramStoredSize(opsize);
        m_wcacheUsed -= opsize;
        m_dramUsed += opsize;

        // The psize be bigger than Packet Dram Size at any time.
        NS_ASSERT_MSG(psize >= packet->GetDramStoredSize(),
                    "The Packet Dram size is bigger than packet size!!!");

        // All Pkt in Dram
        if (packet->GetDramStoredSize() == psize)
        {
            packet->SetLocation(Packet::OFFCHIPBUFFER);
            // Write-in-Cache PKts Num --.
            m_nWcachePackets --;
            m_nDramPackets ++;
        }
    }
    else if (result == PKTREAD)
    {
        // For Dram Read, it won't be interrupted, so just do it all together.
        NS_LOG_DEBUG("\tPktRead: ");

        psize = packet->GetSize();
        opTimes = leftOpCnt;
        opsize = packet->GetDramStoredSize();
        NS_ASSERT_MSG(opsize <= psize, "The Op size must"
                            "be less than the packet size.");

        // tracing
        m_traceDramReadComplete(packet);

        /**
         * Note:
         * The Dram Size should be modified before the atomic Op completed,
         * so that if there is read during the writing period, the counters
         * will not be wrong.
         */
        packet->SubtractMmuDramStoredSize(opsize);
        NS_ASSERT_MSG(m_dramUsed >= opsize, "The Dram left size"
                                "should always be bigger than opsize!!");
        m_dramUsed -= opsize;
    }

    leftOpCnt -= opTimes;
    Time AtomicCompleteTime =
        Seconds(((double)(opTimes * m_dramBurstLength)) / (double)m_dramBusFrequency);

    NS_LOG_DEBUG("\t\tThe Operation Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\t\tOpStartTime: " << Simulator::Now().As(Time::NS) << "!");
    NS_LOG_DEBUG("\t\tAtomic Operating Time: " << AtomicCompleteTime);

    Simulator::Schedule(AtomicCompleteTime,
                        &OffChipBuffer::ScheduleCycleAtomic,
                        this,
                        packet,
                        result,
                        leftOpCnt);
}

void
OffChipBuffer::ScheduleCycleComplete(Ptr<Packet> packet, OffChipBuffer::ArbResult result)
{
    NS_LOG_FUNCTION(this);
    NS_LOG_DEBUG("\tThis cycle complete at " << Simulator::Now());

    uint32_t psize = packet->GetSize();

    if (result == PKTWRITE)
    {
        psize += SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

        // Clear Writing Packets
        m_writingPacket = 0;

        // Add HBM total Packets Counter
        m_stats.nTotalDramStoredPackets++;
        // tracing
        m_traceDramWriteComplete(packet);
    }
    else if (result == PKTREAD)
    {
        // HBM clear
        if (packet->GetDramStoredSize() == 0)
        {
            m_nDramPackets -= 1;
        }
        // After Finished the Packet HBM Read Modify some counters
        m_mmu->FetchComplete(packet);

        // Add target netdevice enqueue to tell the netdevice that
        // Packet has been Read from Buffer. It is Time to send it.
        uint32_t port = packet->GetMmuUsedPort();
        if (!m_node)
        {
            m_node = m_mmu->GetObject<Node>();
            NS_ASSERT_MSG(m_node, "Cannot find node aggregated to this mmu");
        }
        Ptr<NetDevice> dev = m_node->GetDevice(port);
        m_mmu->HandleRequest(dev);
    }

    // There may be need a Gap Time Between Two Packet Handle Cycle.
    if (result == PKTREAD)
    {
        NS_LOG_DEBUG("\tPktRead: ");
    }
    else
    {
        NS_LOG_DEBUG("\tPktWrite: ");
    }

    NS_LOG_DEBUG("\t\tThe Operation Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\t\tEndTime: " << Simulator::Now().As(Time::NS) << "!");

    // Log End Time
    m_lastCycleEndTime = Simulator::Now();

    // Reschedule
    ScheduleCycle();

    return;
}

void
OffChipBuffer::SendWriteRequestComplete(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    NS_LOG_DEBUG("The Write Request Get to The HBM at " << Simulator::Now().As(Time::S));

    // If the Packet is not in wcache now, It means that all Packet has been
    // fetched by switch, so it does not need write to HBM any more, just return.
    if (packet->GetLocation() == Packet::NOTINBUFFER)
    {
        NS_LOG_DEBUG("\t\tCondition 1: Should not in Req Queue! Drop it!");
        return;
    }
    
    // Push the Address into the Write-Req-Queue.
    m_writeRequestVec.push_back(packet);
    NS_LOG_DEBUG("Write Request push in Vec.");

    // If the HBM engine is IDLE Now, Start it.
    if (m_state == IDLE)
    {
        NS_LOG_DEBUG("\tWrite: The Off-Chip-Buffer is free now, just kick it!");
        ScheduleCycle();
    }
}

bool
OffChipBuffer::SendWriteRequestStart(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    NS_LOG_DEBUG("Write Request Send Begin!");
    NS_LOG_DEBUG("The HBM Packet of Write Req is (" << packet->GetUid() << ")");

    uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

    // Check if wcache is still enough for the packet;

    NS_LOG_DEBUG("\tWcache Size:: " << m_wcacheSize << " usedWcacheSize:: " << m_wcacheUsed
                                    << " psize: " << psize);
    // WCache-Overflow ASSERT.
    NS_ASSERT_MSG((m_wcacheSize - m_wcacheUsed) > psize,
                  "The Packet Size should be smaller"
                  "than the Remained wcache Size!");

    // Write in the wcache First.
    // First, Modify some Wcache counters.
    m_wcacheUsed += psize;
    m_nWcachePackets++;

    // Second, add the Address Map.
    // set the Map to be 1 to represent the Packet is in wcache.
    packet->SetLocation(Packet::WCACHE);

    m_traceWcacheWriteComplete(packet);

    // Send Request to HBM.
    // TODO:
    // 1. Check if Schedule 0.0s to be legal.

    if (m_dramBusFrequency)
    {
        if (m_channelDelay == Seconds(0.0))
        {
            SendWriteRequestComplete(packet);
        }
        else
        {
            Simulator::Schedule(m_channelDelay, &OffChipBuffer::SendWriteRequestComplete, this, packet);
        }
    }


    // After wcache Ingress and set req push back into Queue,
    // the Write should return 'true'.
    // TODO:
    // 1. Check if there are some Write-in Failure situation.
    return true;
}

void
OffChipBuffer::CancelWrite(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    /**
     * Note:
     * This func is used to cancel the HBM Write operation. But for the complex
     * mechanism of OffChipBuffer Writing. The Cancel process may have three conditions:
     *
     * 1. The Write Request is in the Channel, not in the Request Vec yet
     * In this condition, the Req in Channel may be a lot. So, we may not be
     * able to find the corresponding req. To solve it, before enqueue in the
     * writeVec, we will check if the req is legal.
     *
     * 2. The Write Request is in waiting the Request Vec now, but not staisfied.
     * Solution: Find the Write Request and Clear it.
     *
     * 3. The write is being done by HBM, but not completed write in.
     * Solution: Stop the HBM Writing Operation, and Start another HBM 'Cycle'.
     */
    uint32_t pDramSize = packet->GetDramStoredSize();
    uint32_t psize = packet->GetSize();
    uint32_t pWcacheSize = psize - pDramSize;

    NS_LOG_DEBUG("Packet Dram Size: " << pDramSize);
    NS_LOG_DEBUG("Packet Wcache Size: " << pWcacheSize);

    // Update some counters.
    m_wcacheUsed -= pWcacheSize;
    m_nWcachePackets--;

    // trace
    m_traceWcacheReadComplete(packet);

    // Condition 3:
    if (m_writingPacket == packet)
    {
        NS_LOG_DEBUG("\t\tCondition 3: Cancel Write operation!");
        m_writingStopFlag = true;
    }
    else
    {
        // Condition 1, 2:
        auto itr = find(m_writeRequestVec.begin(), m_writeRequestVec.end(), packet);
        if (itr == m_writeRequestVec.end())
        {
            // Condition 1.
            // The req is at Channel.
            // Just Print out something.
            NS_LOG_DEBUG("\t\tThe packet that switch want to fetch "
                         "is not in the OffChipBuffer Req Vec!");
        }
        else
        {
            // Condition 2.
            // Clear the m_writeRequestVec
            NS_LOG_DEBUG("\t\tCondition 2: Clear the Request Queue!");
            m_writeRequestVec.erase(itr);

            /**
             * If clear the last write req and it May need to reschedule
             * The Cycle and redo the W/R Arbitration.
             */
            if (m_writeRequestVec.size() == 0 && m_interWriteReqWaitEvent.IsRunning())
            {
                Simulator::Cancel(m_interWriteReqWaitEvent);
                ScheduleCycle();
            }
        }
    }

    // If all in WCache.
    if (packet->GetDramStoredSize() == 0)
    {
        m_mmu->FetchComplete(packet);
    }
}

/*
void
OffChipBuffer::WritetoWCache(Ptr<Packet> packet) {
  NS_LOG_FUNCTION(this << packet);
  NS_LOG_DEBUG("Write Request Send Begin!");
  NS_LOG_DEBUG("The HBM Packet of Write Req is (" << packet->GetUid() << ")");

  uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

  // Check if wcache is still enough for the packet;
  NS_LOG_DEBUG("\tWcache Size:: " << m_wcacheSize << " usedWcacheSize:: " << m_wcacheUsed << " psize: " << psize);
  // WCache-Overflow ASSERT.
  NS_ASSERT_MSG((m_wcacheSize - m_wcacheUsed) > psize,
                "The Packet Size should be smaller"
                "than the Remained wcache Size!");

  // Write in the wcache First.
  // First, Modify some Wcache counters.
  m_wcacheUsed += psize;
  m_nWcachePackets++;

  // Second, add the Address Map.
  // set the Map to be 1 to represent the Packet is in wcache.
  packet->SetLocation(Packet::WCACHE);

  // Add Total packets counters.
  m_stats.nTotalWcacheStoredPackets++;

  m_traceWcacheWriteComplete(packet);
}


bool
OffChipBuffer::SendWriteRequest(Ptr<Packet> packet) {
  NS_LOG_FUNCTION(this);
  // Send Request to HBM.
  NS_LOG_DEBUG("The Write Request Get to The HBM at " << Simulator::Now().As(Time::S));

  // If the Packet is not in wcache now, It means that all Packet has been
  // fetched by switch, so it does not need write to HBM any more, just return.
  if (packet->GetLocation() == Packet::NOTINBUFFER) {
    NS_LOG_DEBUG("\t\tCondition 1: Should not in Req Queue! Drop it!");
    return false;
  }

  // Second, allocate a buffer from buffer pool
  // Acquire the start address of the buffer
  Addr_t addr = m_buffer_pool->Alloc();
  // Assume that HBM should have enough space
  NS_ASSERT(addr != -1);

  // Third, compute the how many times to write the whole packet to HBM
  // One atomic write request is 32B(either in leagcy mode(HBM1) or pesudo channel(HBM2))
  uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
  uint64_t atomic_size = m_dramBitWidth * m_dramAtomicOpLength / 8;
  uint32_t opTimes = psize / atmoic_size;

  if (pisze % atomic_size != 0) {
    opTimes++;
  }
  
  // Finally, send enough write requests to HBM
  // The packet is successfully sent if and only if all requests related to this packet is successfully sent
  for (uint32_t i = 0; i < opTimes; i++) {
    bool ok = m_frontend->receive_external_requests(Request::Type::Write, addr + i * atmoic_size, 0, nullptr);
    // If any one of write request is failed, this packet should be droped and its buffer should be recycled
    if (!ok) {
      NS_LOG_DEBUG("Failed to send write request to HBM! Drop this packet!");
      packet->SetLocation(Packet::NOTINBUFFER);
      m_buffer_pool->Free(addr); 
      return false;
    }
  }

  // If send write request successfully, set dram address of the packet
  packet->SetDramStoreAddr(addr);
  
  // Successfully send all write requests to HBM. 
  return true;
}
*/

bool
OffChipBuffer::Write(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    Packet::Location location = packet->GetLocation();

    // If already in the OFFCHIP or Wcache, Write should return error.
    if (location == Packet::WRITINGTOOFFCHIPBUFFER ||
        location == Packet::OFFCHIPBUFFER ||
        location == Packet::WCACHE)
    {
        return false;
    }

    NS_LOG_DEBUG("OffChipBuffer: Write.");
    NS_LOG_DEBUG("Write Start Time: " << Simulator::Now().As(Time::S));
    NS_LOG_DEBUG("The Write Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\tThe input Packet's output port: " << port << " Queue Index: " << qIndex
                                                      << " Packet Priority: " << priority);

    //WritetoWCache(packet);

    return SendWriteRequestStart(packet);
}

void
OffChipBuffer::SendReadRequestComplete(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    NS_LOG_DEBUG("The Read Request Get to The HBM at " << Simulator::Now().As(Time::S));
    // Push the Req into the Read-Req-Queue
    m_readRequestVec.push_back(packet);
    NS_LOG_DEBUG("Read Request push in Vec");

    // If the HBM Engine is free, start it.
    if (m_state == IDLE)
    {
        NS_LOG_DEBUG("\tThe Off-Chip-Buffer is free now, just kick it!");
        ScheduleCycle();
    }
}

bool
OffChipBuffer::SendReadRequestStart(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    NS_LOG_DEBUG("Read Request Send Begin!");
    NS_LOG_DEBUG("The HBM Packet of Read REQ IS (" << packet->GetUid() << ")");

    // Check whether the Pkt is in wcache or not.
    if (packet->GetLocation() == Packet::WRITINGTOOFFCHIPBUFFER ||
        packet->GetLocation() == Packet::WCACHE)
    {
        NS_ASSERT_MSG(packet->GetDramStoredSize() < packet->GetSize(),
                      "The status of Packet location is not right!");
        // still in wcache not full in HBM.
        NS_LOG_DEBUG("\tWcache hit!!");

        // For all the condition that we directly read the Packet from
        // Wcache, we need to 'Undo' the corresponding Write Operation.
        CancelWrite(packet);
    }

    if (packet->GetLocation() == Packet::WRITINGTOOFFCHIPBUFFER ||
        packet->GetLocation() == Packet::OFFCHIPBUFFER)
    {
        NS_ASSERT_MSG(packet->GetDramStoredSize() != 0,
                     "The Status of Packet Location is not right!");
        // The Packet has some part(or fully) in Dram.
        NS_LOG_DEBUG("\tDram hit!!");

        // Send Request to HBM.
        if (m_channelDelay == Seconds(0.0))
        {
            SendReadRequestComplete(packet);
        }
        else
        {
            Simulator::Schedule(m_channelDelay,
                                &OffChipBuffer::SendReadRequestComplete,
                                this,
                                packet);
        }
    }

    return true;
}

bool
OffChipBuffer::Read(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    Packet::Location location = packet->GetLocation();

    // Not in OffChipBuffer.
    if (location != Packet::WRITINGTOOFFCHIPBUFFER &&
        location != Packet::OFFCHIPBUFFER &&
        location != Packet::WCACHE)
    {
        NS_LOG_ERROR("Could not read the packet which is not in OFFCHIPBUFFER!\n");
        return false;
    }

    NS_LOG_DEBUG("OffChipBuffer: Read!");
    NS_LOG_DEBUG("Read Start Time: " << Simulator::Now().As(Time::S));
    NS_LOG_DEBUG("The Read Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\tThe input Packet's Output port: " << port << " Queue Index: " << qIndex
                                                      << " Packet Priority: " << priority);

    return SendReadRequestStart(packet);
}

uint64_t
OffChipBuffer::GetWcacheUsed() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheUsed;
}

/*
uint64_t
OffChipBuffer::GetDramRemain() const
{
    NS_LOG_FUNCTION(this);
    return m_dramSize - m_dramUsed;
}
*/

uint64_t
OffChipBuffer::GetDramRemain() const
{
    NS_LOG_FUNCTION(this);
    
    return m_bufferPool->GetDramRemain();
}

void
OffChipBuffer::AttachBufferPool(Ptr<BufferPool> bufferPool) {
  NS_LOG_FUNCTION(this << bufferPool);
    
  NS_ASSERT(bufferPool != nullptr);
    
  m_bufferPool = bufferPool;
    
  //m_bufferPool->SetOffChipBuffer(this);
}

void
OffChipBuffer::ReadComplete(Ptr<Packet> packet) {
  NS_LOG_FUNCTION(this << packet);

  // HBM clear
  if (packet->GetDramStoredSize() == 0) {
    m_nDramPackets -= 1;
  }
  // After Finished the Packet HBM Read Modify some counters
  m_mmu->FetchComplete(packet);

  // Add target netdevice enqueue to tell the netdevice that
  // Packet has been Read from Buffer. It is Time to send it.
  uint32_t port = packet->GetMmuUsedPort();
  if (!m_node) {
      m_node = m_mmu->GetObject<Node>();
      NS_ASSERT_MSG(m_node, "Cannot find node aggregated to this mmu");
  }
  
  Ptr<NetDevice> dev = m_node->GetDevice(port);
  m_mmu->HandleRequest(dev);
}

/*
  void
  SetDramSystem(Ramulator::IFrontend* frontend, Ramulator::IMemorySystem* memorysystem) {
    NS_LOG_FUNCTION(this << frontend);
    NS_LOG_FUNCTION(this << memorysystem);

    NS_ASSERT(frontend != nullptr);
    NS_ASSERT(memorysystem != nullptr);
    
    m_frontend = frontend;
    m_memorysystem = memorysystem;
  }
*/

} // namespace ns3
