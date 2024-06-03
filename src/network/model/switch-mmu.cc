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

#include "switch-mmu.h"

#include "ns3/simulator.h"
#include "ns3/boolean.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/object.h"
#include "ns3/packet.h"
#include "ns3/point-to-point-reorder-net-device.h"
#include "ns3/string.h"
#include "ns3/uinteger.h"
#include "ns3/callback.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("SwitchMmu");

NS_OBJECT_ENSURE_REGISTERED(SwitchMmu);

SwitchMmu::Stats::Stats()
    : nTotalStoredPackets(0),
      nTotalBmDropPackets(0),
      nTotalOnChipBufferStoredPackets(0)
{
}

TypeId
SwitchMmu::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::SwitchMmu")
            .SetParent<Object>()
            .SetGroupName("Network")
            .AddConstructor<SwitchMmu>()
            .AddAttribute(
                "SwitchMemType",
                "The Switch memory type(only SRAM or hybrid buffer)",
                EnumValue(SwitchMmu::BufferModel(ONOFFCHIP)),
                MakeEnumAccessor(&SwitchMmu::SetMemType, &SwitchMmu::GetMemType),
                MakeEnumChecker(SwitchMmu::ONCHIP, "OnChip", SwitchMmu::ONOFFCHIP, "OnOffChip"))
            .AddAttribute("OnChipBufferSize",
                          "Onchip buffer size",
                          // I don't why, but without static_cast, there will be linking error
                          UintegerValue(static_cast<uint64_t>(DEFAULT_ONCHIPBUFFER_SIZE)),
                          MakeUintegerAccessor(&SwitchMmu::SetOnChipBufferSize,
                                               &SwitchMmu::GetOnChipBufferSize),
                          MakeUintegerChecker<uint64_t>())
            .AddAttribute("ReorderBufferSize",
                          "Reorder buffer size",
                          UintegerValue(static_cast<uint64_t>(DEFAULT_REORDERBUFFER_SIZE)),
                          MakeUintegerAccessor(&SwitchMmu::SetReorderBufferSize,
                                               &SwitchMmu::GetReorderBufferSize),
                          MakeUintegerChecker<uint64_t>())
            /**
             * Note:
             * As tests suggested: The CreateObject (), calling GetTypeId after
             * Constructor function. So the counters 'resize' work should be finished
             * by setting functions like 'SetPortNum' and 'SetQueueNum'. Also the
             * sequence of Attribute setting function is the sequence of Atrribute.
             * So that the calling sequence will be as follow:
             * SetPortNum -> SetPriorityNum -> SetQueueNum -> Set...
             * If there is a need to refactor the attr here, please pay attention.
             */
            .AddAttribute("PortNumber",
                          "The number of ports",
                          UintegerValue(64),
                          MakeUintegerAccessor(&SwitchMmu::SetNPorts, &SwitchMmu::GetNPorts),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "PriorityNumber",
                "The number of priorities",
                UintegerValue(2),
                MakeUintegerAccessor(&SwitchMmu::SetNPriorities, &SwitchMmu::GetNPriorities),
                MakeUintegerChecker<uint32_t>())
            .AddAttribute("QueueNumber",
                          "The number of queues",
                          UintegerValue(8),
                          MakeUintegerAccessor(&SwitchMmu::SetNQueues, &SwitchMmu::GetNQueues),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("BMAlgorithm",
                          "Buffer management algorithm",
                          EnumValue(SwitchMmu::BmAlgorithm(HW)),
                          MakeEnumAccessor(&SwitchMmu::SetBmAlgorithm, &SwitchMmu::GetBmAlgorithm),
                          MakeEnumChecker(SwitchMmu::HW, "HW", SwitchMmu::YSL, "YSL",
                                          SwitchMmu::TDT, "TDT", SwitchMmu::BASELINE, "BASELINE",
                                          SwitchMmu::FLOWTYPEORIENTED, "FLOWTYPEORIENTED"))
            .AddAttribute("LruUpdateTimeWindow",
                          "The Time between LRU Update Status",
                          TimeValue(MicroSeconds(100)),
                          MakeTimeAccessor(&SwitchMmu::m_updateLruTimeWindow),
                          MakeTimeChecker())
            .AddTraceSource("Store",
                            "A packet has been stored",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceStore),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("Fetch",
                            "A packet has been fetched",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceFetch),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("CheckAdmission",
                            "A packet has been checked admission",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceCheckAdmission),
                            "ns3::Packet::TracedCallback")
            // .AddTraceSource("PacketsInBuffer",
            //                "Number of packets currently stored in the buffer",
            //                MakeTraceSourceAccessor(&SwitchMmu::m_nPackets),
            //                "ns3::TracedValueCallback::Uint32")
            .AddTraceSource("SramReadComplete",
                            "A packet has been read from the SRAM",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceSramReadComplete),
                            "ns3::Packet::TracedCallBack")
            .AddTraceSource("SramWriteComplete",
                            "A packet has been written into SRAM",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceSramWriteComplete),
                            "ns3::Packet::TracedCallBack")
            .AddTraceSource("PacketReadComplete",
                            "A packet has been totally read from HBM",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketReadComplete),
                            "ns3::Packet::TracedCallBack")
            .AddTraceSource("SingleReadRequestComplete",
                            "A read request has finished",
                            MakeTraceSourceAccessor(&SwitchMmu::m_traceSingleReadRequestComplete),
                            "ns3::Packet::TracedCallBack")
        ;

    return tid;
}

TypeId
SwitchMmu::GetInstanceTypeId() const
{
    return GetTypeId();
}

SwitchMmu::SwitchMmu()
{
    NS_LOG_FUNCTION(this);

    m_nPackets = 0;
    m_offChipBuffer = nullptr;

    // Set the default value of HW BM
    m_enableOnChipPdp = true;
    m_cgMax = {{150 * 1024, 100 * 1024},
               {170 * 1024, 120 * 1024},
               {230 * 1024, 170 * 1024}};
    m_cgMin = {{110 * 1024, 70 * 1024},
               {120 * 1024, 80 * 1024},
               {180 * 1024, 110 * 1024}};
    m_longCgQlen = {{130 * 1024, 80 * 1024},
                    {150 * 1024, 90 * 1024},
                    {210 * 1024, 120 * 1024}};
    m_wcacheFullTh = {350 * 1024, 200 * 1024};
    m_wcacheCgTh = {250 * 1024, 150 * 1024};
    m_alphaOfPort = {0.5, 2, 4};
    m_alphaOfPriority = {18, 2};
    m_dramAlphaOfPriority = {18, 2};
    m_wcacheAlphaOfPriority = {18, 2};
    m_alphaOfQueue = {
        {{{8, 6, 5}, {9.0/16, 9.0/16, 9.0/16, 9.0/16, 17.0/32}},
         {{10, 9, 8.5}, {5.0/8, 5.0/8, 5.0/8, 5.0/8, 9.0/16}}},
        {{{32, 16, 12}, {3.0/4, 3.0/4, 3.0/4, 3.0/4, 5.0/8}},
         {{10, 9, 8.5}, {5.0/8, 5.0/8, 5.0/8, 5.0/8, 9.0/16}}},
        {{{64, 32, 16}, {1.0, 1.0, 1.0, 1.0, 3.0/4}},
         {{64, 32, 16}, {1.0, 1.0, 1.0, 1.0, 3.0/4}}}
    };

    m_dramAlphaOfQueue = {{{12, 11, 10}, {3.0 / 4, 3.0 / 4, 3.0 / 4, 3.0 / 4, 5.0 / 8}},
                          {{10, 8, 7}, {5.0 / 8, 5.0 / 8, 5.0 / 8, 5.0 / 8, 9.0 / 16}}};

    m_wcacheAlphaOfQueue = {{{12, 11, 10}, {3.0 / 4, 3.0 / 4, 3.0 / 4, 3.0 / 4, 5.0 / 8}},
                            {{10, 8, 7}, {5.0 / 8, 5.0 / 8, 5.0 / 8, 5.0 / 8, 9.0 / 16}}};

    m_avgQlenUpdateWeight = {0.97, 0.995};
    // Higher Threshold for high Priority.
    m_avgCgThreshold = {(800 << 10), (400 << 10)};
    m_avgBurstThreshold = {(20 << 10), (10 << 10)};

    m_congestionTimeThreshold = {MilliSeconds(10), MilliSeconds(6)};
    m_wcacheCgLowTh = {120 * 1024, 80 * 1024};

    // deter Cg Threshold.
    m_deterCgThLow = {20 << 10, 10 << 10};
    m_deterCgThMid = {40 << 10, 20 << 10};
    m_deterCgThHi = {50 << 10, 30 << 10};

    m_wredTh = {13100000, 13100000};
}

SwitchMmu::~SwitchMmu()
{
    NS_LOG_FUNCTION(this);
}

const SwitchMmu::Stats&
SwitchMmu::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

// Used to track changes in Wcache and Dram registers 
void
SwitchMmu::ReadWcacheComplete(Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_LOG_FUNCTION(this);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pDramSize = packet->GetDramStoredSize();
    uint32_t psize = packet->GetSize();
    uint32_t pWcacheSize = psize - pDramSize;

    m_wcacheQlen[port][priority][qIndex] -= pWcacheSize;
    m_priWcacheUsed[priority] -= pWcacheSize;
}

void
SwitchMmu::WriteWcacheComplete(Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_LOG_FUNCTION(this);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

    m_wcacheQlen[port][priority][qIndex] += psize;
    m_priWcacheUsed[priority] += psize;
}

void
SwitchMmu::ReadDramComplete(Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_LOG_FUNCTION(this);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t dramsize = packet->GetDramStoredSize();

    m_dramQlen[port][priority][qIndex] -= dramsize;
    m_priDramUsed[priority] -= dramsize;
}

void
SwitchMmu::WriteDramComplete(Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_LOG_FUNCTION(this);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t dramsize = packet->GetDramStoredSize();

    m_dramQlen[port][priority][qIndex] += dramsize;
    m_priDramUsed[priority] += dramsize;
    m_wcacheQlen[port][priority][qIndex] -= dramsize;
    m_priWcacheUsed[priority] -= dramsize;
}

void
SwitchMmu::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION(this << node);
    m_node = node;
}

Ptr<Node>
SwitchMmu::GetNode()
{
    NS_LOG_FUNCTION(this);
    return m_node;
}

void
SwitchMmu::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_node = nullptr;
    Object::DoDispose();
}

void
SwitchMmu::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    Object::DoInitialize();
}

void
SwitchMmu::NotifyNewAggregate()
{
    NS_LOG_FUNCTION(this);
    if (!m_node)
    {
        Ptr<Node> node = this->GetObject<Node>();
        // verify that it's a valid node and that
        // the node was not set before
        if (node)
        {
            this->SetNode(node);
        }
    }
    Object::NotifyNewAggregate();
}

void
SwitchMmu::SetMemType(BufferModel type)
{
    NS_LOG_FUNCTION(this << type);

    m_memType = type;
    /**
     * If the switch memory type is the 'Hybrid Buffer', the
     * Off Chip Buffer will be initialized.
     */
    if (m_memType == ONOFFCHIP && m_offChipBuffer == nullptr)
    {
        Ptr<OffChipBuffer> offChipBuffer = CreateObject<OffChipBuffer>();
        AttachOffChipBuffer(offChipBuffer);
    }
}

SwitchMmu::BufferModel
SwitchMmu::GetMemType() const
{
    NS_LOG_FUNCTION(this);
    return m_memType;
}

void
SwitchMmu::SetNPorts(uint32_t nPorts)
{
    NS_LOG_FUNCTION(this << nPorts);

    m_nPorts = nPorts;

    // initialize and resize some counters
    m_activeQueNum.resize(m_nPorts, 0);
    m_priDpUsed.resize(m_nPorts);
    m_qlens.resize(m_nPorts);
    m_alpha.resize(m_nPorts);

    m_cgStatus.resize(m_nPorts);
    m_qUsed.resize(m_nPorts);
    m_qMaxUsed.resize(m_nPorts);
    m_qTotalRcvd.resize(m_nPorts);

    m_portRates.resize(m_nPorts, Gbps100);

    m_wcacheQlen.resize(m_nPorts);
    m_dramQlen.resize(m_nPorts);
    m_sramQlen.resize(m_nPorts);

    // LRU related
    m_cgTimer.resize(m_nPorts);

    // FlowTypeOriented Used.
    m_burstTime.resize(m_nPorts);
    m_avgQlen.resize(m_nPorts);
}

uint32_t
SwitchMmu::GetNPorts() const
{
    NS_LOG_FUNCTION(this);
    return m_nPorts;
}

void
SwitchMmu::SetNQueues(uint32_t nQueues)
{
    NS_LOG_FUNCTION(this << nQueues);

    m_nQueuesPerPort = nQueues;
    // initialize and resize counters.
    for (uint32_t i = 0; i < m_nPorts; i++)
    {
        m_qlens[i].resize(m_nQueuesPerPort, 0);
        // The initial value of alpha is 1.
        m_alpha[i].resize(m_nQueuesPerPort, 1);

        m_cgTimer[i].resize(m_nQueuesPerPort, 0);

        for (uint32_t j = 0; j < m_nPriorities; j++)
        {
            m_qUsed[i][j].resize(m_nQueuesPerPort, 0);
            m_qMaxUsed[i][j].resize(m_nQueuesPerPort, 0);
            m_qTotalRcvd[i][j].resize(m_nQueuesPerPort, 0);
            m_wcacheQlen[i][j].resize(m_nQueuesPerPort, 0);
            m_dramQlen[i][j].resize(m_nQueuesPerPort, 0);
            m_sramQlen[i][j].resize(m_nQueuesPerPort, 0);
            m_cgStatus[i][j].resize(m_nQueuesPerPort, SwitchMmu::STABLE);

            m_burstTime[i][j].resize(m_nQueuesPerPort, Time(0));
            m_avgQlen[i][j].resize(m_nQueuesPerPort, m_deterCgThHi[j % 2]);
        }
    }
}

uint32_t
SwitchMmu::GetNQueues() const
{
    NS_LOG_FUNCTION(this);
    return m_nQueuesPerPort;
}

void
SwitchMmu::SetNPriorities(uint32_t nPriorities)
{
    NS_LOG_FUNCTION(this << nPriorities);

    m_nPriorities = nPriorities;
    // initialize and resize counters
    m_priOnChipUsed.resize(m_nPriorities, 0);
    m_priWcacheUsed.resize(m_nPriorities, 0);
    m_priDramUsed.resize(m_nPriorities, 0);
    for (uint32_t i = 0; i < m_nPorts; i++)
    {
        m_priDpUsed[i].resize(m_nPriorities, 0);
        m_qUsed[i].resize(m_nPriorities);
        m_qMaxUsed[i].resize(m_nPriorities);
        m_qTotalRcvd[i].resize(m_nPriorities);
        m_wcacheQlen[i].resize(m_nPriorities);
        m_dramQlen[i].resize(m_nPriorities);
        m_sramQlen[i].resize(m_nPriorities);
        m_cgStatus[i].resize(m_nPriorities);
        m_burstTime[i].resize(m_nPriorities);
        m_avgQlen[i].resize(m_nPriorities);
    }
}

uint32_t
SwitchMmu::GetNPriorities() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriorities;
}

void
SwitchMmu::SetBmAlgorithm(BmAlgorithm bmtype)
{
    NS_LOG_FUNCTION(this << bmtype);
    m_bmAlgorithm = bmtype;

    if (m_bmAlgorithm == BASELINE)
    {
        SetOnChipBufferSize(10L << 30);
    }

    if (m_bmAlgorithm == YSL)
    {
        UpdateLruTimer();
    }
}

SwitchMmu::BmAlgorithm
SwitchMmu::GetBmAlgorithm() const
{
    NS_LOG_FUNCTION(this);
    return m_bmAlgorithm;
}

void
SwitchMmu::SetOnChipBufferSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_onChipBufferSize = size;
    m_onChipBufferRemain = size;
}

uint64_t
SwitchMmu::GetOnChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferSize;
}

void
SwitchMmu::SetReorderBufferSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_reorderBufferSize = size;
    m_reorderBufferRemain = size;
}

uint64_t
SwitchMmu::GetReorderBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_reorderBufferSize;
}

uint64_t
SwitchMmu::GetReorderBufferRemain() const
{
    NS_LOG_FUNCTION(this);
    return m_reorderBufferRemain;
}

void
SwitchMmu::UpdateReorderBufferRemain(uint32_t pktSize, bool inc)
{
    NS_LOG_FUNCTION(this);
    if (inc)
    {
        NS_ASSERT_MSG(m_reorderBufferRemain + pktSize <= m_reorderBufferSize,
                      "Error when increase reorder buffer remain size");
        m_reorderBufferRemain += pktSize;
    }
    else
    {
        NS_ASSERT_MSG(m_reorderBufferRemain >= 0,
                      "Error when decrease reorder buffer remain size");
        if (m_reorderBufferRemain < pktSize)
        {
            m_reorderBufferRemain = 0;
        }
        else
        {
            m_reorderBufferRemain -= pktSize;
        }
    }
}

uint64_t
SwitchMmu::GetOnChipBufferRemain() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferRemain;
}

void
SwitchMmu::Show()
{
    NS_LOG_FUNCTION(this);
    // LOG OUT The fundamental info about the switch.
    NS_LOG_DEBUG("The Switch Port Num: " << m_nPorts);
    NS_LOG_DEBUG("The Switch Queue Num per port: " << m_nQueuesPerPort);
    NS_LOG_DEBUG("The Switch Priority Num: " << m_nPriorities);
    NS_LOG_DEBUG("The Switch Mem Type: ");
    if (m_memType == ONOFFCHIP)
    {
        NS_LOG_DEBUG("ONOFFCHIP");
        // TODO: add code to show off chip counters
    }
    else
    {
        NS_LOG_DEBUG("ONCHIP");
    }
}

void
SwitchMmu::ShowCounters()
{
    NS_LOG_FUNCTION(this);
    // DEBUG USAGE: Add to the place that you wanna to show counters values.
    NS_LOG_DEBUG("Remain size of onchip buffer: " << m_onChipBufferRemain);

    NS_LOG_DEBUG("Priority Num:  " << m_nPriorities);
    for (uint32_t i = 0; i < m_nPriorities; i++)
    {
        NS_LOG_DEBUG("Priority " << i << " Used onchip counters: " << m_priOnChipUsed[i]);
    }
    for (uint32_t i = 0; i < 4; i++)
    {
        NS_LOG_DEBUG("The Port Index: " << i);
        NS_LOG_DEBUG("\tThe Active Queue Num of this Port: " << m_activeQueNum[i]);
        for (uint32_t j = 0; j < m_nQueuesPerPort; j++)
        {
            NS_LOG_DEBUG("\tThe Queue Index: " << j);
            NS_LOG_DEBUG("\t\tThe Queue Alpha: " << m_alpha[i][j]);
            NS_LOG_DEBUG("\t\tThe Queue Length: " << m_qlens[i][j]);
        }

        for (uint32_t p = 0; p < m_nPriorities; p++)
        {
            NS_LOG_DEBUG("\tThe Priority Num: " << p);
            NS_LOG_DEBUG(
                "\t\tThe Priority Used OnChip in this Destination Port: " << m_priDpUsed[i][p]);
        }
    }

    // TODO: add code to show OffChipBuffer counters
}

void
SwitchMmu::UpdateAvgQlen(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t avgqlen = m_avgQlen[port][priority][qIndex];

    m_avgQlen[port][priority][qIndex] = (uint64_t)((double)avgqlen * m_avgQlenUpdateWeight[priority]
                                    + (double)qlen * (1 - m_avgQlenUpdateWeight[priority]));
}

uint64_t
SwitchMmu::UpdateDroppingRate(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    int64_t now = Simulator::Now().GetInteger();
    int64_t burstTime = m_burstTime[port][priority][qIndex].GetInteger();
    int64_t timeOutTh = m_congestionTimeThreshold[priority].GetInteger();

    return (double)(now - burstTime - timeOutTh) / (double)timeOutTh * 100;
}


void
SwitchMmu::FlowTypeOrientedPacketLocationAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    // This function is about to set the algorithm which help to
    // determine the Buffer Location place of Input Packet.
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t avgqlen = m_avgQlen[port][priority][qIndex];
    uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
    ns3::Time now = Simulator::Now();
    ns3::Time burstTime = m_burstTime[port][priority][qIndex];
    QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);

    if (cgStatus == STABLE)
        UpdateAvgQlen(packet);
    
    if (cgStatus == LIKELYCONGESTION)
    {
        // if the buffer is in high pressure or totaly overtime.
        if ((m_onChipBufferRemain < m_onChipBufferSize / 6 && wcacheUsed > m_wcacheCgLowTh[priority])
            || now - burstTime > 2 * m_congestionTimeThreshold[priority])
        {
            std::cout << port << " " << priority << " " << qIndex << "likelyCg queue facing out of time or wcache pressure high, get to congestion." << std::endl;
            UpdateQueueStatus(port, priority, qIndex, CONGESTION);
        }
    }
    
    // transition a.
    if (avgqlen > m_avgCgThreshold[priority] && cgStatus == STABLE)
    {
        std::cout << port << " " << priority << " " << qIndex << "avgQlen too high, get to burst" << std::endl;
        UpdateQueueStatus(port, priority, qIndex, BURST);
    }
    else if (qlen > avgqlen + m_avgBurstThreshold[priority] &&
            cgStatus == STABLE) 
    {
        std::cout << port << " " << priority << " " << qIndex  << "avgqlen now: " << avgqlen << " qlen now: " << qlen << std::endl;
        std::cout << port << " " << priority << " " << qIndex << "get to burst" << std::endl;
        UpdateQueueStatus(port, priority, qIndex, BURST);
    }
    else if (qlen <= m_avgQlen[port][priority][qIndex] &&
            (cgStatus == BURST || cgStatus == LIKELYCONGESTION))
    {
        // transition b.
        std::cout << port << " " << priority << " " << qIndex << "get back to stable" << std::endl;
        UpdateQueueStatus(port, priority, qIndex, STABLE);
    }
    else if (cgStatus == BURST && burstTime != Time(0) &&
             Simulator::Now() - burstTime > 
             m_congestionTimeThreshold[priority])
    {
        // transition c.
        std::cout << "begin burst Time: " << burstTime << " Now time: " << Simulator::Now() << std::endl;
        if (qlen > m_avgCgThreshold[priority])
        {
            // Not in very high pressure.
            if (wcacheUsed < m_wcacheCgLowTh[priority] || m_onChipBufferRemain > m_onChipBufferSize / 6) {
                std::cout << port << " " << priority << " " << qIndex << "Over Time but the OffChip Pressure is not that high. change to LikelyCg." << std::endl;
                UpdateQueueStatus(port, priority, qIndex, LIKELYCONGESTION);
            }
            else
            {
                std::cout << port << " " << priority << " " << qIndex << "burst TimeOut, get to Congestion." << std::endl;
                UpdateQueueStatus(port, priority, qIndex, CONGESTION);
            }
        }
        else
        {
            m_avgQlen[port][priority][qIndex] = qlen;
            UpdateQueueStatus(port, priority, qIndex, STABLE);
        }
    }
    else if (cgStatus == CONGESTION &&
             qlen < m_deterCgThMid[priority])
    {
        std::cout << port << " " << priority << " " << qIndex << "Congestion get low enough, get to CgMonitor." << std::endl;
        UpdateQueueStatus(port, priority, qIndex, CGMONITOR);
    }
    else if (cgStatus == CGMONITOR)
    {
        // transition e
        if (qlen < m_deterCgThLow[priority])
        {
            std::cout << port << " " << priority << " " << qIndex << "Congestion get low down, get back to stable." << std::endl;
            UpdateQueueStatus(port, priority, qIndex, STABLE);
        }
        else if (qlen > m_deterCgThHi[priority])
        {
            // transition d
            std::cout << port << " " << priority << " " << qIndex << "Congestion get high again, get back to Congestion." << std::endl;
            UpdateQueueStatus(port, priority, qIndex, CONGESTION);
        }
    }
}

SwitchMmu::BmResult
SwitchMmu::FlowTypeOrientedPacketReceptionAlgorithm(Ptr<Packet> packet)
{
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
    uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
    Flow type = down; // TODO: decide the flow type
    BmResult bmResult;
    QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
    PortType portType = m_portRates[port];

    if (cgStatus == STABLE || cgStatus == CGMONITOR)
    {
        if (qlen == 0 && m_onChipBufferRemain >= pktSize)
        {
            // Qlen == 0
            bmResult = BmResult(TO_ONCHIPBUFFER);
        }
        else if (m_onChipBufferRemain >= pktSize &&
        qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
        m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
        (m_enableOnChipPdp == 0 || m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
        m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain - m_priOnChipUsed[priority])))
        {
            // DT enable.
            bmResult = BmResult(TO_ONCHIPBUFFER);
        }
        else if (wcacheUsed < m_wcacheFullTh[priority])
        {
            // offchip.
            bmResult = BmResult(TO_OFFCHIPBUFFER);
        }
        else
        {
            bmResult = BmResult(DROP2);
        }
    }
    else if (cgStatus == BURST || cgStatus == LIKELYCONGESTION)
    {
        if (cgStatus == LIKELYCONGESTION)
        {
            uint64_t r = rand() % 100;

            if (r < UpdateDroppingRate(packet))
            {
                // RED.
                std::cout << port << " " << priority << " " << qIndex << "rand: "
                << UpdateDroppingRate(packet) << "begin burst time:" << m_burstTime[port][priority][qIndex]
                << " Now time: " << Simulator::Now() << std::endl;
                std::cout << "Randome early detection drop." << std::endl;
                bmResult = BmResult(DROP3);
                return bmResult;
            }
        }

        if (wcacheUsed < m_wcacheCgTh[priority] && dramRemain >= pktSize)
        {
            bmResult = BmResult(TO_OFFCHIPBUFFER);
        }
        else if (m_onChipBufferRemain > m_onChipBufferSize / 6 && m_onChipBufferRemain >= pktSize &&
                qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
                m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
                (m_enableOnChipPdp == 0 || m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
                m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain - m_priOnChipUsed[priority])))
        {
            bmResult = BmResult(TO_ONCHIPBUFFER);
        }
        else
        {
            bmResult = BmResult(DROP3);
        }
    }
    else
    {
        // CONGESTION.
        if (qlen < m_deterCgThMid[priority])
        {
            bmResult = BmResult(TO_ONCHIPBUFFER);
        }
        // // For Congestion, we just try to get it all out.
        // // Maybe with posibility to drop. to improve TCP performance.
        // else if (wcacheUsed < m_wcacheLowTh[priority] && dramRemain >= pktSize)
        // {
        //     bmResult = BmResult(TO_OFFCHIPBUFFER);
        // }
        else
        {
            bmResult = BmResult(DROP1);
        }
    }

    return bmResult;
}

SwitchMmu::BmResult
SwitchMmu::CheckFlowTypeOrientedBmAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    // This function is about to set the algorithm which help to
    // determine the Buffer Location place of Input Packet.

    SwitchMmu::FlowTypeOrientedPacketLocationAlgorithm(packet);

	return FlowTypeOrientedPacketReceptionAlgorithm(packet);
}

SwitchMmu::BmResult
SwitchMmu::CheckHWBmAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    // This function is about to set the algorithm which help to
    // determine the Buffer Location place of Input Packet.
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
    uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
    QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
    Flow type = down; // TODO: decide the flow type
    BmResult bmResult;

    PortType portType = m_portRates[port];
    NS_LOG_DEBUG("Port: " << port << "\tQueue: " << qIndex << "\tPriority: " << priority);
    NS_LOG_DEBUG("Queue Length: " << qlen << "\tWcache Used: " << wcacheUsed);
    NS_LOG_DEBUG("Onchip buffer Remain: " << m_onChipBufferRemain
                                          << "\tDRAM Remain: " << dramRemain);
    NS_LOG_DEBUG("Wcache Full Threshold: " << m_wcacheFullTh[priority]
                                           << "\tWcache Congestion Threshold: "
                                           << m_wcacheCgTh[priority]);
    NS_LOG_DEBUG("Congestion Status: " << cgStatus
                                       << "\tLong Congestion Qlen: " << m_longCgQlen[portType][priority]);
    NS_LOG_DEBUG("Enable on-chip buffer PDP: "
                 << m_enableOnChipPdp
                 << "\tOnChip Buffer Used By Priority: " << m_priOnChipUsed[priority]
                 << "\tUsed By Pri&Dp: " << m_priDpUsed[port][priority]);

    if (qlen == 0 && m_onChipBufferRemain >= pktSize)
    {
        bmResult = BmResult(TO_ONCHIPBUFFER);
    }
    else if (qlen + pktSize > m_wredTh[priority])
    {
        bmResult = BmResult(DROP);
    }
    else if (cgStatus == CONGESTION && wcacheUsed >= m_wcacheFullTh[priority])
    {
        bmResult = BmResult(DROP);
    }
    else if (cgStatus == CONGESTION && wcacheUsed >= m_wcacheCgTh[priority] &&
             qlen > m_longCgQlen[portType][priority])
    {
        bmResult = BmResult(DROP);
    }
    else if (cgStatus == CONGESTION && wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
    {
        bmResult = BmResult(TO_OFFCHIPBUFFER);
    }
    else if (m_onChipBufferRemain >= pktSize &&
             qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
             m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
             (m_enableOnChipPdp == 0 ||
              m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
                  m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
                                         m_priOnChipUsed[priority])))
    {
        bmResult = BmResult(TO_ONCHIPBUFFER);
    }
    else if (wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
    {
        bmResult = BmResult(TO_OFFCHIPBUFFER);
    }
    else
    {
        bmResult = BmResult(DROP);
    }
    return bmResult;
}

SwitchMmu::BmResult
SwitchMmu::CheckBaselineBmAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    BmResult bmResult;
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t qlen = m_qUsed[port][priority][qIndex];

    if (qlen + pktSize <= m_wredTh[priority]) 
    {
        bmResult = BmResult(TO_ONCHIPBUFFER);
    }
    else 
    {
        bmResult = BmResult(DROP);
    }
    return bmResult;
}

SwitchMmu::BmResult
SwitchMmu::Check3DTBmAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    // This function is about to set the algorithm which help to
    // determine the Buffer Location place of Input Packet.
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t sramQlen = m_sramQlen[port][priority][qIndex];
    uint32_t wcacheQlen = m_wcacheQlen[port][priority][qIndex];
    uint32_t wcachePri = m_priWcacheUsed[priority];
    uint64_t dramQlen = m_dramQlen[port][priority][qIndex];
    uint64_t dramPri = m_priWcacheUsed[priority];
    uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
    uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
    uint32_t wcacheSize = m_offChipBuffer->GetWcacheSize();
    uint32_t wcacheRemain = wcacheSize - wcacheUsed;
    Flow type = down; // TODO: decide the flow type
    BmResult bmResult;

    PortType portType = m_portRates[port];

    // Note: 3DT Algorithm refers to be 3 DT to different buffer.
    // First Use DT to analyze if there is enough place for WCache.
    // In fact, at most the WCache is low usage while the bandwidth of
    // Hbm has not be ocupied by Input traffic, but for heavy load, The
    // proportion of wcache is actually the proportion of write bandwidth.
    // So we just use it to allocate the bandwidth.
    if (qlen == 0 && m_onChipBufferRemain >= pktSize)
    {
        bmResult = BmResult(TO_ONCHIPBUFFER);
    }
    if (wcacheRemain >= pktSize &&
        wcacheQlen <= m_wcacheAlphaOfQueue[type][priority][qIndex] * wcacheRemain &&
        wcachePri <= m_wcacheAlphaOfPriority[priority] * wcacheRemain)
    {
        // For the allocation by Dram.
        // the capacity is divided for every one.
        if (dramRemain >= pktSize &&
            dramQlen <= m_dramAlphaOfQueue[type][priority][qIndex] * dramRemain &&
            dramPri <= m_dramAlphaOfPriority[priority] * dramRemain)
            bmResult = BmResult(TO_OFFCHIPBUFFER);
        else
            bmResult = BmResult(DROP);
    }
    // If the Bandwidth is bigger than the can be allocate.
    // So we just try to absorb it by SRAM.
    else if (m_onChipBufferRemain >= pktSize &&
             sramQlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
             m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
             (m_enableOnChipPdp == 0 ||
              m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
                  m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
                                         m_priOnChipUsed[priority])))
    {
        bmResult = BmResult(TO_ONCHIPBUFFER);
    }
    else {
        bmResult = BmResult(DROP);
    }

    return bmResult;
}

uint64_t
SwitchMmu::GetDynamicAlphaSramThreshold(uint32_t qIndex)
{
    // With this simple. we just allocate static 10KB for each Queue.

    // 10KB
    return 10UL << 10;
}

SwitchMmu::BmResult
SwitchMmu::CheckYSLBmAlgorithm(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);
    // This function is about to set the algorithm which help to
    // determine the Buffer Location place of Input Packet.
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t qlen = m_qUsed[port][priority][qIndex];
    uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
    uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
    QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
    Flow type = down; // TODO: decide the flow type
    BmResult bmResult;

    PortType portType = m_portRates[port];

    // if (qlen == 0 && m_onChipBufferRemain > pktSize)
    // {
    //     // For good queue, we just let it in OnChipBuffer.
    //     bmResult = BmResult(TO_ONCHIPBUFFER);
    // }
    // else 
    if (qlen + pktSize > m_wredTh[priority])
    {
        bmResult = BmResult(DROP);
    }
    else if (cgStatus == CONGESTION && qlen > 0)
    {
        // For Congestion, we just try to get it all out.
        bmResult = BmResult(DROP);
    }
    else if (wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
    {
        // For the flow that is not bigger than the 
        bmResult = BmResult(TO_OFFCHIPBUFFER);
    }
    else {
        // If the Bandwidth is bigger than the can be allocate.
        // So we just try to absorb it by SRAM.
        if (m_onChipBufferRemain >= pktSize &&
            qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
            m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
            (m_enableOnChipPdp == 0 ||
            m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
                m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
                                        m_priOnChipUsed[priority])))
        {
            bmResult = BmResult(TO_ONCHIPBUFFER);
        }
        else { 
            bmResult = BmResult(DROP);
        }
    } 

	return bmResult;
}


/**
 * TODO:!!! There are still something need to be solved.
 * This Function wanna to give an unified interface of Buffer
 * Management Algorithm so that we can use this API to call diff-
 * erent BM Algorithm, like DT, ABM...But there may be a concern
 * that needs to be addressed: the counters of OnChipBuffer and OffChipBuffer
 * are different. Therefore, it is still doubtful whether a unified
 * interface can be used to implement different BM algorithm.
 */
bool
SwitchMmu::CheckBmAdmission(Ptr<Packet> packet, SwitchMmu::BmResult location)
{
    NS_LOG_FUNCTION(this << packet << location);
    // Left for Future Use.
    return true;
}

SwitchMmu::BmResult
SwitchMmu::FindBufferLocation(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    BmResult result = DROP;
    BmAlgorithm bm = m_bmAlgorithm;

    // BM Switch Here.
    switch (bm)
    {
    case (HW):
        result = CheckHWBmAlgorithm(packet);
        break;
    case (TDT):
        result = Check3DTBmAlgorithm(packet);
        break;
    case (YSL):
        result = CheckYSLBmAlgorithm(packet);
        break;
    case (BASELINE):
        result = CheckBaselineBmAlgorithm(packet);
        break;
    case (FLOWTYPEORIENTED):
        result = CheckFlowTypeOrientedBmAlgorithm(packet);
        break;
    default:
        result = SwitchMmu::TO_OFFCHIPBUFFER;
    }

    // LOG some BM result.
    if (result == SwitchMmu::DROP)
    {
        m_stats.nTotalBmDropPackets++;
    }

    m_traceCheckAdmission(packet, result, m_node);
    return result;
}

SwitchMmu::BmResult
SwitchMmu::CheckIngressAdmission(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t prio = packet->GetMmuUsedPriority();

    // Check the validity of incoming parameters before go into BM algorithm.
    if (packet == nullptr || port >= m_nPorts || qIndex >= m_nQueuesPerPort ||
        prio >= m_nPriorities)
    {
        NS_FATAL_ERROR("The input packet has invalid input parameters!!!");
        return DROP;
    }

    return FindBufferLocation(packet);
}

void
SwitchMmu::Store(Ptr<Packet> packet, SwitchMmu::BmResult location)
{
    NS_LOG_FUNCTION(this << packet << location);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t psize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;

    if (location == DROP)
    {
        NS_LOG_WARN("The Packet should drop but not buffer ingress.");
        return;
    }

    m_nPackets++;
    m_stats.nTotalStoredPackets++;

    if (location == TO_ONCHIPBUFFER)
    {
        NS_ASSERT_MSG(m_onChipBufferRemain >= psize,
                      "When decided to ingress "
                      "packet into OnChipBuffer, the Remained size "
                      "should be larger than packet size.");

        NS_LOG_DEBUG("SwitchMmu: Store in OnChip!");
        m_stats.nTotalOnChipBufferStoredPackets++;
        packet->SetLocation(Packet::ONCHIPBUFFER);
        m_onChipBufferRemain -= psize;
        m_priOnChipUsed[priority] += psize;
        m_priDpUsed[port][priority] += psize;
        
        // Trace
        m_traceSramWriteComplete(packet, m_node);
    }
    else
    {
        NS_LOG_DEBUG("SwitchMmu: Store in OffChip!");
	    m_offChipBuffer->Write(packet);
    }

    // Note Here:
    //
    // After Determine the Packet should be loaded in the Buffer.
    // The counters can be and should be modified immediately no
    // matter where it is decided to save. Because the following
    // input packet and BM algorithm should both take this packet
    // into account. To avoid unexpected count and buffer allocation
    // error!
    if (m_qUsed[port][priority][qIndex] == 0)
    {
        m_activeQueNum[port]++;
    }
    m_qlens[port][qIndex] += psize;
    m_qUsed[port][priority][qIndex] += psize;
    m_qTotalRcvd[port][priority][qIndex] += psize;
    if (m_qUsed[port][priority][qIndex] > m_qMaxUsed[port][priority][qIndex])
    {
        m_qMaxUsed[port][priority][qIndex] = m_qUsed[port][priority][qIndex];
    }

    m_traceStore(packet, m_node);
    
    // ShowCounters ();
}

void
SwitchMmu::FetchComplete(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t psize = packet->GetSize();

    NS_ASSERT_MSG(packet != nullptr, "The Reading Packet should not be NULL ptr!");

    m_qUsed[port][priority][qIndex] -= psize;
    m_qlens[port][qIndex] -= psize;
    if (m_qUsed[port][priority][qIndex] == 0)
    {
        m_activeQueNum[port]--;
    }

    m_nPackets--;

    // Set the Packet Place to be NOTINBUFFER.
    packet->SetLocation(Packet::NOTINBUFFER);

    // Set the flag to tell the reorder model that the packet has been fetched
    packet->SetMmuFetchStatus(true);

    // DEBUG Usage: show counters now.
    // ShowCounters ();
    m_traceFetch(packet, m_node);
    m_tracePacketReadComplete(packet, m_node);
    m_traceSingleReadRequestComplete(packet, m_node);
}

bool
SwitchMmu::Fetch(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t psize = 0;

    if (packet != nullptr)
    {
        psize = packet->GetSize();
    }

    if (packet->GetLocation() == Packet::ONCHIPBUFFER)
    // The packet is in the OnChipBuffer(SRAM).
    {
        // Get packet Out.
        m_onChipBufferRemain += psize;
        m_priOnChipUsed[priority] -= psize;
        m_priDpUsed[port][priority] -= psize;

        packet->SetReadStart(m_memorySystem->GetCurrentTime());
        packet->SetReadDelay(0);
        packet->SetReadEnd(m_memorySystem->GetCurrentTime());

        // Packets in onchip buffer are considered to be completely fetched
        // immediately. So set the counters back here.
        FetchComplete(packet);

        // Trace.
        m_traceSramReadComplete(packet, m_node);
    }
    else if (packet->GetLocation() == Packet::WRITINGTOOFFCHIPBUFFER ||
             packet->GetLocation() == Packet::OFFCHIPBUFFER ||
             packet->GetLocation() == Packet::WCACHE)
    {
        // The packet is in the OffChipBuffer(WCache or HBM).
        return m_offChipBuffer->Read(packet);
    }
    else
    {
        NS_LOG_ERROR("Cannot Read the Packet which is not in Buffer!");
        return false;
    }

    return true;
}

void
SwitchMmu::SetOnChipPdpStatus(bool status)
{
    NS_LOG_FUNCTION(this << status);
    m_enableOnChipPdp = status;
}

void
SwitchMmu::SetQueueLevelAlpha(uint32_t flowType, uint32_t qIndex, uint32_t priority, uint32_t alpha)
{
    NS_LOG_FUNCTION(this << flowType << priority << qIndex << alpha);
    m_alphaOfQueue[Gbps100][flowType][priority][qIndex] = alpha;
}

void
SwitchMmu::SetPriorityLevelAlpha(uint32_t prior, uint32_t alpha)
{
    NS_LOG_FUNCTION(this << prior << alpha);
    m_alphaOfPriority[prior] = alpha;
}

void
SwitchMmu::SetPortLevelAlpha(uint32_t port, uint32_t alpha)
{
    NS_LOG_FUNCTION(this << port << alpha);
    m_alphaOfPort[Gbps100] = alpha;
}

void
SwitchMmu::SetPortRateType(uint32_t port, PortType type)
{
    NS_LOG_FUNCTION(this << port << type);
    m_portRates[port] = type;
}

SwitchMmu::PortType
SwitchMmu::GetPortRateType(uint32_t port)
{
    NS_LOG_FUNCTION(this << port);
    return m_portRates[port];
}

void
SwitchMmu::SetWcacheFullTh(uint32_t prior, uint64_t th)
{
    NS_LOG_FUNCTION(this << prior << th);
    m_wcacheFullTh[prior] = th;
}

void
SwitchMmu::SetWcacheCgTh(uint32_t prior, uint64_t th)
{
    NS_LOG_FUNCTION(this << prior << th);
    m_wcacheCgTh[prior] = th;
}

void
SwitchMmu::SetCgMin(uint32_t pri, uint64_t th)
{
    NS_LOG_FUNCTION(this << pri << th);
    m_cgMin[Gbps100][pri] = th;
}

void
SwitchMmu::SetCgMax(uint32_t pri, uint64_t th)
{
    NS_LOG_FUNCTION(this << pri << th);
    m_cgMax[Gbps100][pri] = th;
}

SwitchMmu::QueueStatus
SwitchMmu::GetHWCgStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
{
    NS_LOG_FUNCTION(this << port << qIndex << pri);
    PortType type = m_portRates[port];
    if (m_qUsed[port][pri][qIndex] > m_cgMax[type][pri])
    {
        m_cgStatus[port][pri][qIndex] = CONGESTION;
    }
    else if (m_cgStatus[port][pri][qIndex] == true && m_qUsed[port][pri][qIndex] < m_cgMin[type][pri])
    {
        m_cgStatus[port][pri][qIndex] = STABLE;
    }

    // For HW they just use it to classified Congestion or not.
    return m_cgStatus[port][pri][qIndex];
}

void
SwitchMmu::SetLongCgQlen(uint32_t pri, uint64_t qlen)
{
    NS_LOG_FUNCTION(this << pri << qlen);
    m_longCgQlen[Gbps100][pri] = qlen;
}

Ptr<OffChipBuffer>
SwitchMmu::GetOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer;
}

void
SwitchMmu::AttachOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer)
{
    NS_LOG_FUNCTION(this << offChipBuffer);
    m_offChipBuffer = offChipBuffer;
    m_offChipBuffer->SetMmu(this);

    if (m_node != nullptr)
        m_offChipBuffer->SetNode(m_node);

    m_offChipBuffer->TraceConnectWithoutContext(
        "WCacheWriteComplete",
        MakeCallback(&SwitchMmu::WriteWcacheComplete, this));
}

void
SwitchMmu::RegisterDeviceHandler(DeviceHandler handler, Ptr<NetDevice> device)
{
    NS_LOG_FUNCTION(this << &handler << device);
    struct SwitchMmu::DeviceHandlerEntry entry;
    entry.handler = handler;
    entry.device = device;
    m_handlers.push_back(entry);
}

void
SwitchMmu::UnregisterDeviceHandler(DeviceHandler handler)
{
    NS_LOG_FUNCTION(this << &handler);
    for (DeviceHandlerList::iterator i = m_handlers.begin(); i != m_handlers.end(); i++)
    {
        if (i->handler.IsEqual(handler))
        {
            m_handlers.erase(i);
            break;
        }
    }
}

bool
SwitchMmu::HandleRequest(Ptr<NetDevice> dev)
{
    NS_LOG_FUNCTION(this << dev);
    bool found = false;
    for (DeviceHandlerList::iterator i = m_handlers.begin(); i != m_handlers.end(); i++)
    {
        if (!(i->device) || ((i->device) && i->device == dev))
        {
            i->handler();
            found = true;
        }
    }
    return found;
}

uint64_t
SwitchMmu::GetNPackets() const
{
    NS_LOG_FUNCTION(this);

    return m_nPackets;
}

uint64_t
SwitchMmu::GetQueueUsedBuffer(uint32_t port, uint32_t priority, uint32_t qIndex) const
{
    NS_LOG_FUNCTION(this);

    return m_qUsed[port][priority][qIndex];
}

uint64_t
SwitchMmu::GetQueueMaxUsedBuffer(uint32_t port, uint32_t priority, uint32_t qIndex) const
{
    NS_LOG_FUNCTION(this);

    return m_qMaxUsed[port][priority][qIndex];
}

uint64_t
SwitchMmu::GetQueueTotalReceived(uint32_t port, uint32_t priority, uint32_t qIndex) const
{
    NS_LOG_FUNCTION(this);

    return m_qTotalRcvd[port][priority][qIndex];
}

void
SwitchMmu::UpdateQueueStatus(uint32_t port, uint32_t priority, uint32_t qIndex, QueueStatus status)
{
    NS_LOG_FUNCTION(this);

    if (status == STABLE || status == CONGESTION)
    {
        if (m_avgQlen[port][priority][qIndex] > m_avgCgThreshold[priority])
        {
            m_avgQlen[port][priority][qIndex] = m_deterCgThMid[priority];
        }
        // set valid time
        m_burstTime[port][priority][qIndex] = Time(0);
    }
    else if (status == BURST)
    {
        // set burst time
        m_burstTime[port][priority][qIndex] = Simulator::Now();
        if (m_avgQlen[port][priority][qIndex] > m_avgCgThreshold[priority]) {
            m_avgQlen[port][priority][qIndex] = m_avgQlen[port][priority][qIndex] / 2;
        }

    }

    m_cgStatus[port][priority][qIndex] = status;
}

void
SwitchMmu::SelectLRUCongestion()
{
    NS_LOG_FUNCTION(this);

    uint32_t maxI = 0;
    uint32_t maxJ = 0;
    uint32_t maxT = 0;
    uint32_t CgQueue = 0;

    // Timer to figure the Congestion Control.
    for (uint32_t i = 0; i < m_nPorts; i++)
    {
        for (uint32_t j = 0; j < m_nQueuesPerPort; j++)
        {
            if (m_cgStatus[i][0][j] == BURST)
            {
                if (m_cgTimer[i][j] > 100)
                {
                    m_cgStatus[i][0][j] = CONGESTION;
                    CgQueue ++;
                    break;
                }

                if (maxT < m_cgTimer[i][j] && m_cgStatus[i][0][j] == BURST)
                {
                    maxT = m_cgTimer[i][j];
                    maxI = i;
                    maxJ = j;
                }
            }
        }
    }

    if (CgQueue == 0 && m_cgTimer[maxI][maxJ] > 10)
    {
        m_cgStatus[maxI][0][maxJ] = CONGESTION;
    }

}

void
SwitchMmu::UpdateLruTimer()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < m_nPorts; i++)
    {
        for (uint32_t j = 0; j < m_nQueuesPerPort; j++)
        {
            if (m_cgStatus[i][0][j] == BURST) {
                m_cgTimer[i][j] ++;
            }
        }
    }

    Simulator::Schedule(m_updateLruTimeWindow, &SwitchMmu::UpdateLruTimer, this);
}

SwitchMmu::QueueStatus
SwitchMmu::GetTimerQueueStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
{
    NS_LOG_FUNCTION(this << port << qIndex << pri);

    // Maybe Timer.

    // For HW they just use it to classified Congestion or not.
    return m_cgStatus[port][pri][qIndex];
}

SwitchMmu::QueueStatus
SwitchMmu::GetQueueStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
{
    NS_LOG_FUNCTION(this);
    BmAlgorithm bm = m_bmAlgorithm;
    SwitchMmu::QueueStatus status;

    // BM Congestion Switch Here.
    switch (bm)
    {
    case (HW):
        status = GetHWCgStatus(port, qIndex, pri);
        break;
    case (TDT):
        status = GetHWCgStatus(port, qIndex, pri);
        break;
    case (YSL):
        status = GetTimerQueueStatus(port, qIndex, pri);
        break;
    default:
        status = m_cgStatus[port][pri][qIndex];
    }

    return status;
}

void 
SwitchMmu::AddBufferPool(Ptr<BufferPool> bufferPool)
{
    NS_LOG_FUNCTION(this << bufferPool);
    
    NS_ASSERT(bufferPool != nullptr);

    m_bufferPool = bufferPool;

    Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(m_bufferPool);
    
    if (m_node != nullptr)
        contiguous->SetNode(m_node);
    
    contiguous->TraceConnectWithoutContext(
        "DramReadComplete",
        MakeCallback(&SwitchMmu::ReadDramComplete, this));
    contiguous->TraceConnectWithoutContext(
        "DramWriteComplete",
        MakeCallback(&SwitchMmu::WriteDramComplete, this));
    contiguous->TraceConnectWithoutContext(
        "WCacheReadComplete",
        MakeCallback(&SwitchMmu::ReadWcacheComplete, this));
}

Ptr<BufferPool>
SwitchMmu::GetBufferPool() const
{
    NS_LOG_FUNCTION(this);

    return m_bufferPool;
}

void
SwitchMmu::AddMemorySystem(Ptr<MemorySystem> memorySystem)
{
    NS_LOG_FUNCTION(this << memorySystem);

    NS_ASSERT(memorySystem != nullptr);

    m_memorySystem = memorySystem;
}

Ptr<MemorySystem>
SwitchMmu::GetMemorySystem() const
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem;
}

} // namespace ns3
