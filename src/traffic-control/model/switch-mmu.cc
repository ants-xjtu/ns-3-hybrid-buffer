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
#include "admission-control.h"
#include "DT-admission-control.h"
#include "eviction-control.h"
#include "DT-eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "output-queue-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/simulator.h"
#include "ns3/boolean.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/object.h"
#include "ns3/packet.h"
#include "ns3/string.h"
#include "ns3/uinteger.h"
#include "ns3/callback.h"
#include "ns3/ipv4-header.h"
#include "ns3/ipv4-queue-disc-item.h"

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("SwitchMmu");

NS_OBJECT_ENSURE_REGISTERED(SwitchMmu);

ATTRIBUTE_HELPER_CPP(MmuFloatPriomap);
ATTRIBUTE_HELPER_CPP(MmuIntegerPriomap);

std::ostream&
operator<<(std::ostream& os, const MmuFloatPriomap& priomap)
{
    std::copy(priomap.begin(), priomap.end() - 1, std::ostream_iterator<uint16_t>(os, " "));
    os << priomap.back();
    return os;
}

std::istream&
operator>>(std::istream& is, MmuFloatPriomap& priomap)
{
    for (int i = 0; i < SwitchMmu::MAX_PRIORITY_NUM; i++)
    {
        if (!(is >> priomap[i]))
        {
            NS_FATAL_ERROR("Incomplete priomap specification ("
                           << i << " values provided, 8 required)");
        }
    }
    return is;
}

std::ostream&
operator<<(std::ostream& os, const MmuIntegerPriomap& priomap)
{
    std::copy(priomap.begin(), priomap.end() - 1, std::ostream_iterator<uint16_t>(os, " "));
    os << priomap.back();
    return os;
}

std::istream&
operator>>(std::istream& is, MmuIntegerPriomap& priomap)
{
    for (int i = 0; i < SwitchMmu::MAX_PRIORITY_NUM; i++)
    {
        if (!(is >> priomap[i]))
        {
            NS_FATAL_ERROR("Incomplete priomap specification ("
                           << i << " values provided, 8 required)");
        }
    }
    return is;
}

SwitchMmu::RouterConfig::RouterConfig()
    : nPort(SwitchMmu::MAX_PORT_NUM),
    nPriority(SwitchMmu::MAX_PRIORITY_NUM),
    sramBufferSize(OnChipBuffer::DEFAULT_SRAM_BUFFER_SIZE),
    sramBufferNum(OnChipBuffer::DEFAULT_SRAM_BUFFER_NUM),
    dramBufferSize(OffChipBuffer::DEFAULT_DRAM_BUFFER_SIZE),
    dramBufferNum(OffChipBuffer::DEFAULT_DRAM_BUFFER_NUM),
    dramAtomicOpsize(MemorySystem::DEFAULT_DRAM_ATOMIC_OPSIZE),
    dramConfigPath(MemorySystem::DEFAULT_DRAM_CONFIG_PATH),
    writeBufferSize(OffChipBuffer::DEFAULT_WRITE_BUFFER_SIZE),
    writeBufferNum(OffChipBuffer::DEFAULT_WRITE_BUFFER_NUM),
    prefetchBufferSize(SwitchMmu::DEFAULT_PREFETCH_BUFFER_SIZE),
    admissionPolicy(SwitchMmu::DEFAULT_ADMISSION_POLICY),
    evictionPolicy(SwitchMmu::DEFAULT_EVICTION_POLICY),
    queueType(VirtualOutputQueueManager::QueueType::HYBRID)
{
    NS_LOG_FUNCTION(this);
}

void
SwitchMmu::RouterConfig::Print(std::ostream& os) const
{
    NS_LOG_FUNCTION(this);
    
    os << std::endl
        << "Router Config: " 
        << std::endl
        << "Port: " << nPort 
        << std::endl
        << "Priority: " << nPriority
        << std::endl
        << "Sram Buffer Size: " << sramBufferSize
        << std::endl
        << "Sram Buffer Num: " << sramBufferNum
        << std::endl
        << "Dram Buffer Size: " << dramBufferSize
        << std::endl
        << "Dram Buffer Num: " << dramBufferNum
        << std::endl
        << "Write Buffer Size: " << writeBufferSize
        << std::endl
        << "Write Buffer Num: " << writeBufferNum
        << std::endl
        << "Dram Atomic Op Size: " << dramAtomicOpsize
        << std::endl
        << "Dram Config Path " << dramConfigPath
        << std::endl
        << "Prefetch Buffer Size: " << prefetchBufferSize
        << std::endl
        << "Admission Policy: " << SwitchMmu::ToString(admissionPolicy)
        << std::endl
        << "Eviction Policy: " << SwitchMmu::ToString(evictionPolicy)
        << std::endl
        << "VOQ Type: " << VirtualOutputQueueManager::ToString(queueType)
        << std::endl;

    os << std::endl;
}

std::string
SwitchMmu::ToString(AdmissionPolicy policy)
{
    switch (policy) {
        case (AdmissionPolicy::DT):
            return "DT";
        case (AdmissionPolicy::TRAFFIC_AWARE):
            return "Traffic Aware";
        default:
            return "Unknown";
    }
}

std::string
SwitchMmu::ToString(EvictionPolicy policy)
{
    switch (policy) {
        case (EvictionPolicy::DT):
            return "DT";
        case (EvictionPolicy::TRAFFIC_AWARE):
            return "Traffic Aware";
        default:
            return "Unknown";
    }
}

SwitchMmu::Stats::Stats()
    : nTotalBufferedPackets(0),
      nTotalBufferedBytes(0),
      nTotalSramBufferedPackets(0),
      nTotalSramBufferedBytes(0),
      nTotalDramBufferedPackets(0),
      nTotalDramBufferedBytes(0),
      nTotalDroppedPackets(0),
      nTotalDroppedBytes(0)
{
    NS_LOG_FUNCTION(this);
}

uint64_t 
SwitchMmu::Stats::GetNTotalBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return nTotalBufferedPackets;
}

uint64_t 
SwitchMmu::Stats::GetNTotalBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalBufferedBytes;
}

uint64_t 
SwitchMmu::Stats::GetNTotalSramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return nTotalSramBufferedPackets;
}

uint64_t 
SwitchMmu::Stats::GetNTotalSramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalSramBufferedBytes;
}

uint64_t 
SwitchMmu::Stats::GetNTotalDramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDramBufferedPackets;
}

uint64_t 
SwitchMmu::Stats::GetNTotalDramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDramBufferedBytes;
}

uint64_t
SwitchMmu::Stats::GetNTotalDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDroppedPackets;
}

uint64_t 
SwitchMmu::Stats::GetNTotalDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDroppedBytes;
}

TypeId
SwitchMmu::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::SwitchMmu")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<SwitchMmu>()
            .AddAttribute(
                "PortNum",
                "Number of ports",
                UintegerValue(SwitchMmu::MAX_PORT_NUM),
                MakeUintegerAccessor(&SwitchMmu::SetNPort, &SwitchMmu::GetNPort),
                MakeUintegerChecker<uint32_t>(1, SwitchMmu::MAX_PORT_NUM))
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(SwitchMmu::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&SwitchMmu::SetNPriority, &SwitchMmu::GetNPriority),
                MakeUintegerChecker<uint32_t>(1, SwitchMmu::MAX_PRIORITY_NUM))
            .AddTraceSource("PacketArrive",
                            "Router Reveice a packet",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketArrival),
                            "ns3::SwitchMmu::TracedCallback")
            .AddTraceSource("PacketEnqueue",
                            "Enqueue a packet to VOQ",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketEnqueued),
                            "ns3::SwitchMmu::TracedCallback")
            .AddTraceSource("PacketDequeue",
                            "Dequeue a packet from VOQ",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketDequeued),
                            "ns3::SwitchMmu::TracedCallback")
            .AddTraceSource("PacketDrop",
                            "Drop one packet before enqueue",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketDropped),
                            "ns3::SwitchMmu::TracedCallback")
            .AddTraceSource("PacketEvict",
                            "Evict a packet to dram",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePacketEvicted),
                            "ns3::SwitchMmu::TracedCallback")
            .AddTraceSource("PortSend",
                            "Dequeue a packet from output queue",
                            MakeTraceSourceAccessor(&SwitchMmu::m_tracePortSend),
                            "ns3::SwitchMmu::TracedCallback")
        ;

    return tid;
}

SwitchMmu::SwitchMmu()
{
    NS_LOG_FUNCTION(this);

    // Set the default value of HW BM
    // m_enableOnChipPdp = true;
    // m_cgMax = {{150 * 1024, 100 * 1024},
    //            {170 * 1024, 120 * 1024},
    //            {230 * 1024, 170 * 1024}};
    // m_cgMin = {{110 * 1024, 70 * 1024},
    //            {120 * 1024, 80 * 1024},
    //            {180 * 1024, 110 * 1024}};
    // m_longCgQlen = {{130 * 1024, 80 * 1024},
    //                 {150 * 1024, 90 * 1024},
    //                 {210 * 1024, 120 * 1024}};
    // m_wcacheFullTh = {350 * 1024, 200 * 1024};
    // m_wcacheCgTh = {250 * 1024, 150 * 1024};
    // m_alphaOfPort = {0.5, 2, 4};
    // m_alphaOfPriority = {18, 2};
    // m_dramAlphaOfPriority = {18, 2};
    // m_wcacheAlphaOfPriority = {18, 2};
    // m_alphaOfQueue = {
    //     {{{8, 6, 5}, {9.0/16, 9.0/16, 9.0/16, 9.0/16, 17.0/32}},
    //      {{10, 9, 8.5}, {5.0/8, 5.0/8, 5.0/8, 5.0/8, 9.0/16}}},
    //     {{{32, 16, 12}, {3.0/4, 3.0/4, 3.0/4, 3.0/4, 5.0/8}},
    //      {{10, 9, 8.5}, {5.0/8, 5.0/8, 5.0/8, 5.0/8, 9.0/16}}},
    //     {{{64, 32, 16}, {1.0, 1.0, 1.0, 1.0, 3.0/4}},
    //      {{64, 32, 16}, {1.0, 1.0, 1.0, 1.0, 3.0/4}}}
    // };

    // m_dramAlphaOfQueue = {{{12, 11, 10}, {3.0 / 4, 3.0 / 4, 3.0 / 4, 3.0 / 4, 5.0 / 8}},
    //                       {{10, 8, 7}, {5.0 / 8, 5.0 / 8, 5.0 / 8, 5.0 / 8, 9.0 / 16}}};

    // m_wcacheAlphaOfQueue = {{{12, 11, 10}, {3.0 / 4, 3.0 / 4, 3.0 / 4, 3.0 / 4, 5.0 / 8}},
    //                         {{10, 8, 7}, {5.0 / 8, 5.0 / 8, 5.0 / 8, 5.0 / 8, 9.0 / 16}}};

    // m_avgQlenUpdateWeight = {0.97, 0.995};
    // // Higher Threshold for high Priority.
    // m_avgCgThreshold = {(800 << 10), (400 << 10)};
    // m_avgBurstThreshold = {(20 << 10), (10 << 10)};

    // m_congestionTimeThreshold = {MilliSeconds(10), MilliSeconds(6)};
    // m_wcacheCgLowTh = {120 * 1024, 80 * 1024};

    // // deter Cg Threshold.
    // m_deterCgThLow = {20 << 10, 10 << 10};
    // m_deterCgThMid = {40 << 10, 20 << 10};
    // m_deterCgThHi = {50 << 10, 30 << 10};

    // m_wredTh = {13100000, 13100000};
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

void
SwitchMmu::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_offChipBuffer = nullptr;
    m_onChipBuffer = nullptr;
    m_admissionControl = nullptr;
    m_evictionControl = nullptr;
    m_voqManager = nullptr;
    for (auto &oq_manager : m_oqManager) {
        oq_manager = nullptr;
    }
    Object::DoDispose();
}

void
SwitchMmu::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    if (GetOffChipBuffer() == nullptr) {
        Ptr<OffChipBuffer> offChipBuffer = CreateObjectWithAttributes<OffChipBuffer>();
        SetOffChipBuffer(offChipBuffer);
        NS_ASSERT_MSG(m_offChipBuffer, "SwitchMmu::DoInitialize: off chip buffer not set");
        AggregateObject(m_offChipBuffer);
    }

    if (GetOnChipBuffer() == nullptr) {
        Ptr<OnChipBuffer> onChipBuffer = CreateObjectWithAttributes<OnChipBuffer>();
        SetOnChipBuffer(onChipBuffer);
        NS_ASSERT_MSG(m_onChipBuffer, "SwitchMmu::DoInitialize: on chip buffer not set");
        AggregateObject(m_onChipBuffer);
    }

    if (GetEvictionControl() == nullptr) {
        // default DT eviction
        Ptr<EvictionControl> evictionControl = CreateObjectWithAttributes<DTEvictionControl>(
            "PortNum", UintegerValue(32),
            "PriorityNum", UintegerValue(8)
        );
        SetEvictionControl(evictionControl);
        NS_ASSERT_MSG(m_evictionControl, "SwitchMmu::DoInitialize: eviction control not set");
        AggregateObject(m_evictionControl);
    }

    if (GetAdmissionControl() == nullptr) {
        // default DT admission
        Ptr<AdmissionControl> admissionControl = CreateObjectWithAttributes<DTAdmissionControl>(
            "PriorityNum", UintegerValue(8)
        );
        SetAdmissionControl(admissionControl);
        NS_ASSERT_MSG(m_admissionControl, "SwitchMmu::DoInitialize: admission control not set");
        AggregateObject(m_admissionControl);
    }

    if (GetVOQManager() == nullptr) {
        Ptr<VirtualOutputQueueManager> voqManager = CreateObjectWithAttributes<VirtualOutputQueueManager>(
            "PortNum", UintegerValue(32),
            "PriorityNum", UintegerValue(8),
            "MaxSize", QueueSizeValue(QueueSize("100MB")),
            "QueueType", EnumValue(VirtualOutputQueueManager::QueueType::HYBRID)
        );
        SetVOQManager(voqManager);
        NS_ASSERT_MSG(m_voqManager, "SwitchMmu::DoInitialize: VOQ manager not set");
        AggregateObject(m_voqManager);
    }

    NS_ASSERT_MSG(m_oqManager.size() == m_nPort, "SwitchMmu::DoInitialize: OQ manager size mismatch");
    for (uint32_t port = 0; port < m_nPort; port++) {
        Ptr<OutputQueueManager> oqManager = GetOQManager(port);
        NS_ASSERT_MSG(oqManager, "SwitchMmu::DoInitialize: OQ manager not set");
        // initialize OQ manager
        oqManager->Initialize();
    }

    Object::DoInitialize();
}

void
SwitchMmu::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this << nPort);
    m_nPort = nPort;
}

uint32_t
SwitchMmu::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

void
SwitchMmu::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this << nPriority);
    m_nPriority = nPriority;
}

uint32_t
SwitchMmu::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void
SwitchMmu::SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer)
{
    NS_LOG_FUNCTION(this);

    offChipBuffer->SetReadCompleteCallback(MakeCallback(&SwitchMmu::ReadComplete, this));
    offChipBuffer->SetEvictCallback(MakeCallback(&SwitchMmu::EvictNextBatch, this));
    offChipBuffer->SetDramEnqueueCallback(MakeCallback(&SwitchMmu::PacketEnqueuedDram, this));

    m_offChipBuffer = offChipBuffer;
}

Ptr<OffChipBuffer>
SwitchMmu::GetOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer;
}

void
SwitchMmu::SetOnChipBuffer(Ptr<OnChipBuffer> onChipBuffer)
{
    NS_LOG_FUNCTION(this);
    onChipBuffer->SetReadCompleteCallback(MakeCallback(&SwitchMmu::ReadComplete, this));
    m_onChipBuffer = onChipBuffer;
}

Ptr<OnChipBuffer>
SwitchMmu::GetOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer;
}

void
SwitchMmu::SetAdmissionControl(Ptr<AdmissionControl> admissionControl)
{
    NS_LOG_FUNCTION(this);
    m_admissionControl = admissionControl;
}

Ptr<AdmissionControl>
SwitchMmu::GetAdmissionControl() const
{
    NS_LOG_FUNCTION(this);
    return m_admissionControl;
}

void
SwitchMmu::SetEvictionControl(Ptr<EvictionControl> evictionControl)
{
    NS_LOG_FUNCTION(this);
    m_evictionControl = evictionControl;
}

Ptr<EvictionControl>
SwitchMmu::GetEvictionControl() const
{
    NS_LOG_FUNCTION(this);
    return m_evictionControl;
}

void 
SwitchMmu::SetVOQManager(Ptr<VirtualOutputQueueManager> voqManager)
{
    NS_LOG_FUNCTION(this);
    m_voqManager = voqManager;

    // set callback
    m_voqManager->SetSendCallback(MakeCallback(&SwitchMmu::PacketDequeued, this));
    m_voqManager->SetEnqueueCallback(MakeCallback(&SwitchMmu::PacketEnqueued, this));
    m_voqManager->SetEvictCallback(MakeCallback(&SwitchMmu::PacketEvicted, this));
}

Ptr<VirtualOutputQueueManager> 
SwitchMmu::GetVOQManager() const
{
    NS_LOG_FUNCTION(this);
    return m_voqManager;
}

void 
SwitchMmu::SetOQManager(std::vector<Ptr<OutputQueueManager>> oqManager)
{
    NS_LOG_FUNCTION(this);
    m_oqManager = oqManager;
}

void 
SwitchMmu::AddOQManager(Ptr<OutputQueueManager> oqManager)
{
    NS_LOG_FUNCTION(this);

    oqManager->SetSendCreditCallback(MakeCallback(&SwitchMmu::CreditReceived, this));
    oqManager->TraceConnectWithoutContext(
        "PacketDequeue", 
        MakeCallback(&SwitchMmu::PortSend, this)
    );
    
    m_oqManager.emplace_back(oqManager);
}

const std::vector<Ptr<OutputQueueManager>>& 
SwitchMmu::GetOQManager() const
{
    NS_LOG_FUNCTION(this);
    return m_oqManager;
}

Ptr<OutputQueueManager> 
SwitchMmu::GetOQManager(size_t index) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(index < m_oqManager.size(), "SwitchMmu::GetOQManager: index out of range");
    return m_oqManager[index];
}

uint64_t 
SwitchMmu::GetOnChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetOnChipBufferSize();
}

uint64_t 
SwitchMmu::GetNFreeOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetNFreeOnChipBuffer();
}

uint64_t 
SwitchMmu::GetOffChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetOffChipBufferSize();
}

uint64_t 
SwitchMmu::GetNFreeOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNFreeOffChipBuffer();
}

uint64_t 
SwitchMmu::GetWriteBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetWriteBufferSize();
}

uint64_t 
SwitchMmu::GetNFreeWriteBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNFreeWriteBuffer();
}

uint64_t 
SwitchMmu::GetNTotalBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalBufferedPackets();
}

uint64_t 
SwitchMmu::GetNTotalBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalBufferedBytes();
}

uint64_t 
SwitchMmu::GetNTotalSramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalSramBufferedPackets();
}

uint64_t 
SwitchMmu::GetNTotalSramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalSramBufferedBytes();
}

uint64_t 
SwitchMmu::GetNTotalDramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalDramBufferedPackets();
}

uint64_t 
SwitchMmu::GetNTotalDramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalDramBufferedBytes();
}

uint64_t
SwitchMmu::GetNTotalDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalDroppedPackets();
}

uint64_t 
SwitchMmu::GetNTotalDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNTotalDroppedBytes();
}

void
SwitchMmu::CheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);

    // do admission control
    AdmissionControl::AdmissionCheckResult res; 
    res = m_admissionControl->CheckAdmission(item);

    PacketAdmissionChecked(item, res);
}

void
SwitchMmu::PacketAdmissionChecked(Ptr<QueueDiscItem> item, AdmissionControl::AdmissionCheckResult res)
{
    NS_LOG_FUNCTION(this);

    // trace arrival
    m_tracePacketArrival(item, GetObject<Node>());

    if (res == AdmissionControl::AdmissionCheckResult::DROP) {
        // drop this packet
        m_voqManager->DropBeforeEnqueue(item);
        
        PacketDropped(item);
    } else {
        // enqueue it to sram / dram
        item->GetPacket()->SetMmuFetchStatus(false);
        item->GetPacket()->SetRank(0); // default is 0

        // note: allocate buffer first
        // sram buffer id and occupy should be set first
        m_onChipBuffer->Write(item);

        // then enqueue it to voq
        m_voqManager->Enqueue(item);
    }
}

void
SwitchMmu::PacketDropped(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    // update statistic
    m_stats.nTotalDroppedBytes += item->GetSize();
    m_stats.nTotalDroppedPackets += 1;
    
    m_tracePacketDropped(GetObject<Node>());
}

void
SwitchMmu::PacketEnqueued(uint32_t port, Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "packet enqueued" << std::endl;

    // update statistic
    m_stats.nTotalSramBufferedBytes += item->GetSize();
    m_stats.nTotalSramBufferedPackets += 1;
    m_stats.nTotalBufferedPackets += 1;
    m_stats.nTotalBufferedBytes += item->GetSize();

    m_tracePacketEnqueued(GetObject<Node>());
    
    // send credit on packet enqueue
    Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
    NS_ASSERT_MSG(oq_manager, "SwitchMmu::PacketEnqueued: cannot get oq manager");
    // std::cout << "send credit request" << std::endl;
    oq_manager->CreditRequest();

    // std::cout << "try evict voq" << std::endl;
    // check eviction
    Simulator::ScheduleNow(&SwitchMmu::CheckEviction, this);
}

void
SwitchMmu::CreditReceived(uint32_t portId, uint64_t credit)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "credit received" << std::endl;
    // schedule one batch on receiving credits
    m_voqManager->Run(portId, credit);
}

void
SwitchMmu::PacketDequeued(uint32_t port, std::vector<Ptr<QueueDiscItem>> &items)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "voq dequeued" << std::endl;

    NS_ASSERT_MSG(!items.empty(), "SwitchMmu::PacketDequeued: dequeued packets is empty");

    bool dequeue_dram = false;
    Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
    for (auto &item : items) {
        if (item->GetPacket()->GetLocation() == Packet::Location::SRAM 
            || item->GetPacket()->GetLocation() == Packet::Location::EVICT) {
            // dequeue from sram
            Packet::Location location = item->GetPacket()->GetLocation();
            NS_ASSERT_MSG(
                location == Packet::Location::SRAM, 
                "SwitchMmu::PacketDequeued: sram dequeue location error"
            );
            
            //  std::cout << "dequeue from sram: " << item->GetPacket()->GetUid() << std::endl;
            m_stats.nTotalSramBufferedBytes -= item->GetSize();
            m_stats.nTotalSramBufferedPackets -= 1;
        } else {
            // dequeue from dram
            // packet may be in evict queue, wbuffer or dram
            // std::cout << "dequeue from dram: " << item->GetPacket()->GetUid() << std::endl;
            Packet::Location location = item->GetPacket()->GetLocation();
            NS_ASSERT_MSG(
                (location == Packet::Location::DRAM) || (location == Packet::Location::WBUFFER) || (location == Packet::Location::EVICT), 
                "SwitchMmu::PacketDequeued: dram dequeue location error"
            );

            dequeue_dram = true;
            m_stats.nTotalDramBufferedBytes -= item->GetSize();
            m_stats.nTotalDramBufferedPackets -= 1;
        }
        m_stats.nTotalBufferedPackets -= 1;
        m_stats.nTotalBufferedBytes -= item->GetSize();

        item->GetPacket()->SetReadStart(Simulator::Now());

        m_tracePacketDequeued(GetObject<Node>());
        // read from sram
        if (!dequeue_dram) {
            m_onChipBuffer->Read(item);
        }
        // send it to egress
        oq_manager->Enqueue(item);
    }

    if (dequeue_dram) {
        // read from dram
        OffChipBuffer::PacketBundle bundle;
        // make bundle
        bundle.m_items = items;
        m_offChipBuffer->Read(bundle);
    }

    Simulator::ScheduleNow(&SwitchMmu::CheckEviction, this);
}

void
SwitchMmu::PacketEvicted(std::vector<Ptr<QueueDiscItem>> &items)
{
    NS_LOG_FUNCTION(this);

    OffChipBuffer::PacketBundle bundle;

    // std::cout << "wbuffer size: " << m_offChipBuffer->GetWriteBufferSize() << std::endl;

    // make bundle
    bundle.m_dramBufferOccupy = 1;
    for (auto &item : items) {
        // packet should be buffered in sram or evict queue
        Packet::Location location = item->GetPacket()->GetLocation();
        NS_ASSERT_MSG(
            (location == Packet::Location::SRAM) || (location == Packet::Location::EVICT), 
            "SwitchMmu::PacketDequeued: dram dequeue location error"
        );

        bundle.m_items.emplace_back(item);
        uint64_t write_buffer_size = m_offChipBuffer->GetWriteBufferSize();
        uint64_t buffer_occupy = (item->GetSize() + write_buffer_size - 1) / write_buffer_size;
        // std::cout << "buffer occupy per packet: " << buffer_occupy << std::endl;
        bundle.m_writeBufferOccupy += buffer_occupy;
    }

    for (auto &item : items) {
        m_stats.nTotalSramBufferedBytes -= item->GetSize();
        m_stats.nTotalSramBufferedPackets -= 1;
        m_stats.nTotalDramBufferedBytes += item->GetSize();
        m_stats.nTotalDramBufferedPackets += 1;

        m_tracePacketEvicted(GetObject<Node>());
        // read from sram and send to dram
        m_onChipBuffer->Read(item, false); 
    }

    // std::cout << "bundle dram buffers: " << bundle.m_dramBufferOccupy << std::endl;
    // std::cout << "bundle sram buffers: " << bundle.m_sramBufferOccupy << std::endl;
    // std::cout << "bundle packets: " << bundle.m_items.size() << std::endl;

    // send to off chip buffer
    m_offChipBuffer->Write(bundle);
}

void
SwitchMmu::PacketEnqueuedDram(std::vector<Ptr<QueueDiscItem>> &items)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(items.size() > 0, "SwitchMmu::PacketEnqueuedDram: packets evict to dram is empty");
    // update location
    for (auto &item : items) {
        Ptr<Packet> packet = item->GetPacket();
        // std::cout << "packet loaction: " << packet << ", " << packet->GetLocation() << std::endl;
        packet->SetLocation(Packet::Location::DRAM);
        // std::cout << "packet enqueued dram: " << packet << ", " << packet->GetLocation() << std::endl;
    }
    // std::cout << "update location to dram" << std::endl;

    uint32_t port = items[0]->GetPacket()->GetMmuUsedPort();

    // try to dequeue packet, in case voq stuck on dram packets
    Ptr<OutputQueueManager> oqManager = GetOQManager(port);
    oqManager->CreditRequest();
}

void
SwitchMmu::EvictNextBatch()
{
    NS_LOG_FUNCTION(this);
    // evict next batch
    m_voqManager->Evict();
}

void
SwitchMmu::ReadComplete(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "read complete" << std::endl;
    uint32_t port = item->GetPacket()->GetMmuUsedPort();

    item->GetPacket()->SetReadEnd(Simulator::Now());

    // std::cout << "read complete" << std::endl;
    // item->GetPacket()->SetLocation(Packet::Location::ONCHIPBUFFER);
    NS_ASSERT_MSG(
        !item->GetPacket()->GetMmuFetchStatus(), 
        "SwitchMmu::ReadComplete: packet has already been fetched"
    );
    item->GetPacket()->SetMmuFetchStatus(true);

    // try to schedule from output queue
    Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
    oq_manager->Run();
}

void
SwitchMmu::PortSend(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_tracePortSend(item, GetObject<Node>());
}

void
SwitchMmu::CheckEviction()
{
    NS_LOG_FUNCTION(this);
    m_voqManager->Evict();
}

// void
// SwitchMmu::UpdateAvgQlen(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t avgqlen = m_avgQlen[port][priority][qIndex];

//     m_avgQlen[port][priority][qIndex] = (uint64_t)((double)avgqlen * m_avgQlenUpdateWeight[priority]
//                                     + (double)qlen * (1 - m_avgQlenUpdateWeight[priority]));
// }

// uint64_t
// SwitchMmu::UpdateDroppingRate(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     int64_t now = Simulator::Now().GetInteger();
//     int64_t burstTime = m_burstTime[port][priority][qIndex].GetInteger();
//     int64_t timeOutTh = m_congestionTimeThreshold[priority].GetInteger();

//     return (double)(now - burstTime - timeOutTh) / (double)timeOutTh * 100;
// }


// void
// SwitchMmu::FlowTypeOrientedPacketLocationAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this);
//     // This function is about to set the algorithm which help to
//     // determine the Buffer Location place of Input Packet.
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t avgqlen = m_avgQlen[port][priority][qIndex];
//     uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
//     ns3::Time now = Simulator::Now();
//     ns3::Time burstTime = m_burstTime[port][priority][qIndex];
//     QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);

//     if (cgStatus == STABLE)
//         UpdateAvgQlen(packet);
    
//     if (cgStatus == LIKELYCONGESTION)
//     {
//         // if the buffer is in high pressure or totaly overtime.
//         if ((m_onChipBufferRemain < m_onChipBufferSize / 6 && wcacheUsed > m_wcacheCgLowTh[priority])
//             || now - burstTime > 2 * m_congestionTimeThreshold[priority])
//         {
//             std::cout << port << " " << priority << " " << qIndex << "likelyCg queue facing out of time or wcache pressure high, get to congestion." << std::endl;
//             UpdateQueueStatus(port, priority, qIndex, CONGESTION);
//         }
//     }
    
//     // transition a.
//     if (avgqlen > m_avgCgThreshold[priority] && cgStatus == STABLE)
//     {
//         std::cout << port << " " << priority << " " << qIndex << "avgQlen too high, get to burst" << std::endl;
//         UpdateQueueStatus(port, priority, qIndex, BURST);
//     }
//     else if (qlen > avgqlen + m_avgBurstThreshold[priority] &&
//             cgStatus == STABLE) 
//     {
//         std::cout << port << " " << priority << " " << qIndex  << "avgqlen now: " << avgqlen << " qlen now: " << qlen << std::endl;
//         std::cout << port << " " << priority << " " << qIndex << "get to burst" << std::endl;
//         UpdateQueueStatus(port, priority, qIndex, BURST);
//     }
//     else if (qlen <= m_avgQlen[port][priority][qIndex] &&
//             (cgStatus == BURST || cgStatus == LIKELYCONGESTION))
//     {
//         // transition b.
//         std::cout << port << " " << priority << " " << qIndex << "get back to stable" << std::endl;
//         UpdateQueueStatus(port, priority, qIndex, STABLE);
//     }
//     else if (cgStatus == BURST && burstTime != Time(0) &&
//              Simulator::Now() - burstTime > 
//              m_congestionTimeThreshold[priority])
//     {
//         // transition c.
//         std::cout << "begin burst Time: " << burstTime << " Now time: " << Simulator::Now() << std::endl;
//         if (qlen > m_avgCgThreshold[priority])
//         {
//             // Not in very high pressure.
//             if (wcacheUsed < m_wcacheCgLowTh[priority] || m_onChipBufferRemain > m_onChipBufferSize / 6) {
//                 std::cout << port << " " << priority << " " << qIndex << "Over Time but the OffChip Pressure is not that high. change to LikelyCg." << std::endl;
//                 UpdateQueueStatus(port, priority, qIndex, LIKELYCONGESTION);
//             }
//             else
//             {
//                 std::cout << port << " " << priority << " " << qIndex << "burst TimeOut, get to Congestion." << std::endl;
//                 UpdateQueueStatus(port, priority, qIndex, CONGESTION);
//             }
//         }
//         else
//         {
//             m_avgQlen[port][priority][qIndex] = qlen;
//             UpdateQueueStatus(port, priority, qIndex, STABLE);
//         }
//     }
//     else if (cgStatus == CONGESTION &&
//              qlen < m_deterCgThMid[priority])
//     {
//         std::cout << port << " " << priority << " " << qIndex << "Congestion get low enough, get to CgMonitor." << std::endl;
//         UpdateQueueStatus(port, priority, qIndex, CGMONITOR);
//     }
//     else if (cgStatus == CGMONITOR)
//     {
//         // transition e
//         if (qlen < m_deterCgThLow[priority])
//         {
//             std::cout << port << " " << priority << " " << qIndex << "Congestion get low down, get back to stable." << std::endl;
//             UpdateQueueStatus(port, priority, qIndex, STABLE);
//         }
//         else if (qlen > m_deterCgThHi[priority])
//         {
//             // transition d
//             std::cout << port << " " << priority << " " << qIndex << "Congestion get high again, get back to Congestion." << std::endl;
//             UpdateQueueStatus(port, priority, qIndex, CONGESTION);
//         }
//     }
// }

// SwitchMmu::BmResult
// SwitchMmu::FlowTypeOrientedPacketReceptionAlgorithm(Ptr<Packet> packet)
// {
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
//     uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
//     Flow type = down; // TODO: decide the flow type
//     BmResult bmResult;
//     QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
//     PortType portType = m_portRates[port];

//     if (cgStatus == STABLE || cgStatus == CGMONITOR)
//     {
//         if (qlen == 0 && m_onChipBufferRemain >= pktSize)
//         {
//             // Qlen == 0
//             bmResult = BmResult(TO_ONCHIPBUFFER);
//         }
//         else if (m_onChipBufferRemain >= pktSize &&
//         qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
//         m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
//         (m_enableOnChipPdp == 0 || m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
//         m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain - m_priOnChipUsed[priority])))
//         {
//             // DT enable.
//             bmResult = BmResult(TO_ONCHIPBUFFER);
//         }
//         else if (wcacheUsed < m_wcacheFullTh[priority])
//         {
//             // offchip.
//             bmResult = BmResult(TO_OFFCHIPBUFFER);
//         }
//         else
//         {
//             bmResult = BmResult(DROP2);
//         }
//     }
//     else if (cgStatus == BURST || cgStatus == LIKELYCONGESTION)
//     {
//         if (cgStatus == LIKELYCONGESTION)
//         {
//             uint64_t r = rand() % 100;

//             if (r < UpdateDroppingRate(packet))
//             {
//                 // RED.
//                 std::cout << port << " " << priority << " " << qIndex << "rand: "
//                 << UpdateDroppingRate(packet) << "begin burst time:" << m_burstTime[port][priority][qIndex]
//                 << " Now time: " << Simulator::Now() << std::endl;
//                 std::cout << "Randome early detection drop." << std::endl;
//                 bmResult = BmResult(DROP3);
//                 return bmResult;
//             }
//         }

//         if (wcacheUsed < m_wcacheCgTh[priority] && dramRemain >= pktSize)
//         {
//             bmResult = BmResult(TO_OFFCHIPBUFFER);
//         }
//         else if (m_onChipBufferRemain > m_onChipBufferSize / 6 && m_onChipBufferRemain >= pktSize &&
//                 qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
//                 m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
//                 (m_enableOnChipPdp == 0 || m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
//                 m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain - m_priOnChipUsed[priority])))
//         {
//             bmResult = BmResult(TO_ONCHIPBUFFER);
//         }
//         else
//         {
//             bmResult = BmResult(DROP3);
//         }
//     }
//     else
//     {
//         // CONGESTION.
//         if (qlen < m_deterCgThMid[priority])
//         {
//             bmResult = BmResult(TO_ONCHIPBUFFER);
//         }
//         // // For Congestion, we just try to get it all out.
//         // // Maybe with posibility to drop. to improve TCP performance.
//         // else if (wcacheUsed < m_wcacheLowTh[priority] && dramRemain >= pktSize)
//         // {
//         //     bmResult = BmResult(TO_OFFCHIPBUFFER);
//         // }
//         else
//         {
//             bmResult = BmResult(DROP1);
//         }
//     }

//     return bmResult;
// }

// SwitchMmu::BmResult
// SwitchMmu::CheckFlowTypeOrientedBmAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this);
//     // This function is about to set the algorithm which help to
//     // determine the Buffer Location place of Input Packet.

//     SwitchMmu::FlowTypeOrientedPacketLocationAlgorithm(packet);

// 	return FlowTypeOrientedPacketReceptionAlgorithm(packet);
// }

// SwitchMmu::BmResult
// SwitchMmu::CheckHWBmAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this << packet);
//     // This function is about to set the algorithm which help to
//     // determine the Buffer Location place of Input Packet.
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
//     uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
//     QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
//     Flow type = down; // TODO: decide the flow type
//     BmResult bmResult;

//     PortType portType = m_portRates[port];
//     NS_LOG_DEBUG("Port: " << port << "\tQueue: " << qIndex << "\tPriority: " << priority);
//     NS_LOG_DEBUG("Queue Length: " << qlen << "\tWcache Used: " << wcacheUsed);
//     NS_LOG_DEBUG("Onchip buffer Remain: " << m_onChipBufferRemain
//                                           << "\tDRAM Remain: " << dramRemain);
//     NS_LOG_DEBUG("Wcache Full Threshold: " << m_wcacheFullTh[priority]
//                                            << "\tWcache Congestion Threshold: "
//                                            << m_wcacheCgTh[priority]);
//     NS_LOG_DEBUG("Congestion Status: " << cgStatus
//                                        << "\tLong Congestion Qlen: " << m_longCgQlen[portType][priority]);
//     NS_LOG_DEBUG("Enable on-chip buffer PDP: "
//                  << m_enableOnChipPdp
//                  << "\tOnChip Buffer Used By Priority: " << m_priOnChipUsed[priority]
//                  << "\tUsed By Pri&Dp: " << m_priDpUsed[port][priority]);

//     if (qlen == 0 && m_onChipBufferRemain >= pktSize)
//     {
//         bmResult = BmResult(TO_ONCHIPBUFFER);
//     }
//     else if (qlen + pktSize > m_wredTh[priority])
//     {
//         bmResult = BmResult(DROP);
//     }
//     else if (cgStatus == CONGESTION && wcacheUsed >= m_wcacheFullTh[priority])
//     {
//         bmResult = BmResult(DROP);
//     }
//     else if (cgStatus == CONGESTION && wcacheUsed >= m_wcacheCgTh[priority] &&
//              qlen > m_longCgQlen[portType][priority])
//     {
//         bmResult = BmResult(DROP);
//     }
//     else if (cgStatus == CONGESTION && wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
//     {
//         bmResult = BmResult(TO_OFFCHIPBUFFER);
//     }
//     else if (m_onChipBufferRemain >= pktSize &&
//              qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
//              m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
//              (m_enableOnChipPdp == 0 ||
//               m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
//                   m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
//                                          m_priOnChipUsed[priority])))
//     {
//         bmResult = BmResult(TO_ONCHIPBUFFER);
//     }
//     else if (wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
//     {
//         bmResult = BmResult(TO_OFFCHIPBUFFER);
//     }
//     else
//     {
//         bmResult = BmResult(DROP);
//     }
//     return bmResult;
// }

// SwitchMmu::BmResult
// SwitchMmu::CheckBaselineBmAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this << packet);
//     BmResult bmResult;
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint64_t qlen = m_qUsed[port][priority][qIndex];

//     if (qlen + pktSize <= m_wredTh[priority]) 
//     {
//         bmResult = BmResult(TO_ONCHIPBUFFER);
//     }
//     else 
//     {
//         bmResult = BmResult(DROP);
//     }
//     return bmResult;
// }

// SwitchMmu::BmResult
// SwitchMmu::Check3DTBmAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this << packet);
//     // This function is about to set the algorithm which help to
//     // determine the Buffer Location place of Input Packet.
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t sramQlen = m_sramQlen[port][priority][qIndex];
//     uint32_t wcacheQlen = m_wcacheQlen[port][priority][qIndex];
//     uint32_t wcachePri = m_priWcacheUsed[priority];
//     uint64_t dramQlen = m_dramQlen[port][priority][qIndex];
//     uint64_t dramPri = m_priWcacheUsed[priority];
//     uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
//     uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
//     uint32_t wcacheSize = m_offChipBuffer->GetWcacheSize();
//     uint32_t wcacheRemain = wcacheSize - wcacheUsed;
//     Flow type = down; // TODO: decide the flow type
//     BmResult bmResult;

//     PortType portType = m_portRates[port];

//     // Note: 3DT Algorithm refers to be 3 DT to different buffer.
//     // First Use DT to analyze if there is enough place for WCache.
//     // In fact, at most the WCache is low usage while the bandwidth of
//     // Hbm has not be ocupied by Input traffic, but for heavy load, The
//     // proportion of wcache is actually the proportion of write bandwidth.
//     // So we just use it to allocate the bandwidth.
//     if (qlen == 0 && m_onChipBufferRemain >= pktSize)
//     {
//         bmResult = BmResult(TO_ONCHIPBUFFER);
//     }
//     if (wcacheRemain >= pktSize &&
//         wcacheQlen <= m_wcacheAlphaOfQueue[type][priority][qIndex] * wcacheRemain &&
//         wcachePri <= m_wcacheAlphaOfPriority[priority] * wcacheRemain)
//     {
//         // For the allocation by Dram.
//         // the capacity is divided for every one.
//         if (dramRemain >= pktSize &&
//             dramQlen <= m_dramAlphaOfQueue[type][priority][qIndex] * dramRemain &&
//             dramPri <= m_dramAlphaOfPriority[priority] * dramRemain)
//             bmResult = BmResult(TO_OFFCHIPBUFFER);
//         else
//             bmResult = BmResult(DROP);
//     }
//     // If the Bandwidth is bigger than the can be allocate.
//     // So we just try to absorb it by SRAM.
//     else if (m_onChipBufferRemain >= pktSize &&
//              sramQlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
//              m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
//              (m_enableOnChipPdp == 0 ||
//               m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
//                   m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
//                                          m_priOnChipUsed[priority])))
//     {
//         bmResult = BmResult(TO_ONCHIPBUFFER);
//     }
//     else {
//         bmResult = BmResult(DROP);
//     }

//     return bmResult;
// }

// uint64_t
// SwitchMmu::GetDynamicAlphaSramThreshold(uint32_t qIndex)
// {
//     // With this simple. we just allocate static 10KB for each Queue.

//     // 10KB
//     return 10UL << 10;
// }

// SwitchMmu::BmResult
// SwitchMmu::CheckYSLBmAlgorithm(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this);
//     // This function is about to set the algorithm which help to
//     // determine the Buffer Location place of Input Packet.
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t pktSize = packet->GetSize() + IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint64_t qlen = m_qUsed[port][priority][qIndex];
//     uint64_t dramRemain = m_offChipBuffer->GetDramRemain();
//     uint32_t wcacheUsed = m_offChipBuffer->GetWcacheUsed();
//     QueueStatus cgStatus = GetQueueStatus(port, qIndex, priority);
//     Flow type = down; // TODO: decide the flow type
//     BmResult bmResult;

//     PortType portType = m_portRates[port];

//     // if (qlen == 0 && m_onChipBufferRemain > pktSize)
//     // {
//     //     // For good queue, we just let it in OnChipBuffer.
//     //     bmResult = BmResult(TO_ONCHIPBUFFER);
//     // }
//     // else 
//     if (qlen + pktSize > m_wredTh[priority])
//     {
//         bmResult = BmResult(DROP);
//     }
//     else if (cgStatus == CONGESTION && qlen > 0)
//     {
//         // For Congestion, we just try to get it all out.
//         bmResult = BmResult(DROP);
//     }
//     else if (wcacheUsed < m_wcacheFullTh[priority] && dramRemain >= pktSize)
//     {
//         // For the flow that is not bigger than the 
//         bmResult = BmResult(TO_OFFCHIPBUFFER);
//     }
//     else {
//         // If the Bandwidth is bigger than the can be allocate.
//         // So we just try to absorb it by SRAM.
//         if (m_onChipBufferRemain >= pktSize &&
//             qlen <= m_alphaOfQueue[portType][type][priority][qIndex] * m_onChipBufferRemain &&
//             m_priOnChipUsed[priority] < m_alphaOfPriority[priority] * m_onChipBufferRemain &&
//             (m_enableOnChipPdp == 0 ||
//             m_priDpUsed[port][priority] * (m_alphaOfPriority[priority] + 1) <
//                 m_alphaOfPort[portType] * (m_alphaOfPriority[priority] * m_onChipBufferRemain -
//                                         m_priOnChipUsed[priority])))
//         {
//             bmResult = BmResult(TO_ONCHIPBUFFER);
//         }
//         else { 
//             bmResult = BmResult(DROP);
//         }
//     } 

// 	return bmResult;
// }


// /**
//  * TODO:!!! There are still something need to be solved.
//  * This Function wanna to give an unified interface of Buffer
//  * Management Algorithm so that we can use this API to call diff-
//  * erent BM Algorithm, like DT, ABM...But there may be a concern
//  * that needs to be addressed: the counters of OnChipBuffer and OffChipBuffer
//  * are different. Therefore, it is still doubtful whether a unified
//  * interface can be used to implement different BM algorithm.
//  */
// bool
// SwitchMmu::CheckBmAdmission(Ptr<Packet> packet, SwitchMmu::BmResult location)
// {
//     NS_LOG_FUNCTION(this << packet << location);
//     // Left for Future Use.
//     return true;
// }

// SwitchMmu::BmResult
// SwitchMmu::FindBufferLocation(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this << packet);
//     BmResult result = DROP;
//     BmAlgorithm bm = m_bmAlgorithm;

//     // BM Switch Here.
//     switch (bm)
//     {
//     case (HW):
//         result = CheckHWBmAlgorithm(packet);
//         break;
//     case (TDT):
//         result = Check3DTBmAlgorithm(packet);
//         break;
//     case (YSL):
//         result = CheckYSLBmAlgorithm(packet);
//         break;
//     case (BASELINE):
//         result = CheckBaselineBmAlgorithm(packet);
//         break;
//     case (FLOWTYPEORIENTED):
//         result = CheckFlowTypeOrientedBmAlgorithm(packet);
//         break;
//     default:
//         result = SwitchMmu::TO_OFFCHIPBUFFER;
//     }

//     // LOG some BM result.
//     if (result == SwitchMmu::DROP)
//     {
//         m_stats.nTotalBmDropPackets++;
//     }

//     m_traceCheckAdmission(packet, result, m_node);
//     return result;
// }

// SwitchMmu::BmResult
// SwitchMmu::CheckIngressAdmission(Ptr<Packet> packet)
// {
//     NS_LOG_FUNCTION(this << packet);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t prio = packet->GetMmuUsedPriority();

//     // Check the validity of incoming parameters before go into BM algorithm.
//     if (packet == nullptr || port >= m_nPorts || qIndex >= m_nQueuesPerPort ||
//         prio >= m_nPriorities)
//     {
//         NS_FATAL_ERROR("The input packet has invalid input parameters!!!");
//         return DROP;
//     }

//     return FindBufferLocation(packet);
// }


// SwitchMmu::QueueStatus
// SwitchMmu::GetHWCgStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
// {
//     NS_LOG_FUNCTION(this << port << qIndex << pri);
//     PortType type = m_portRates[port];
//     if (m_qUsed[port][pri][qIndex] > m_cgMax[type][pri])
//     {
//         m_cgStatus[port][pri][qIndex] = CONGESTION;
//     }
//     else if (m_cgStatus[port][pri][qIndex] == true && m_qUsed[port][pri][qIndex] < m_cgMin[type][pri])
//     {
//         m_cgStatus[port][pri][qIndex] = STABLE;
//     }

//     // For HW they just use it to classified Congestion or not.
//     return m_cgStatus[port][pri][qIndex];
// }

// void
// SwitchMmu::UpdateQueueStatus(uint32_t port, uint32_t priority, uint32_t qIndex, QueueStatus status)
// {
//     NS_LOG_FUNCTION(this);

//     if (status == STABLE || status == CONGESTION)
//     {
//         if (m_avgQlen[port][priority][qIndex] > m_avgCgThreshold[priority])
//         {
//             m_avgQlen[port][priority][qIndex] = m_deterCgThMid[priority];
//         }
//         // set valid time
//         m_burstTime[port][priority][qIndex] = Time(0);
//     }
//     else if (status == BURST)
//     {
//         // set burst time
//         m_burstTime[port][priority][qIndex] = Simulator::Now();
//         if (m_avgQlen[port][priority][qIndex] > m_avgCgThreshold[priority]) {
//             m_avgQlen[port][priority][qIndex] = m_avgQlen[port][priority][qIndex] / 2;
//         }

//     }

//     m_cgStatus[port][priority][qIndex] = status;
// }

// void
// SwitchMmu::SelectLRUCongestion()
// {
//     NS_LOG_FUNCTION(this);

//     uint32_t maxI = 0;
//     uint32_t maxJ = 0;
//     uint32_t maxT = 0;
//     uint32_t CgQueue = 0;

//     // Timer to figure the Congestion Control.
//     for (uint32_t i = 0; i < m_nPorts; i++)
//     {
//         for (uint32_t j = 0; j < m_nQueuesPerPort; j++)
//         {
//             if (m_cgStatus[i][0][j] == BURST)
//             {
//                 if (m_cgTimer[i][j] > 100)
//                 {
//                     m_cgStatus[i][0][j] = CONGESTION;
//                     CgQueue ++;
//                     break;
//                 }

//                 if (maxT < m_cgTimer[i][j] && m_cgStatus[i][0][j] == BURST)
//                 {
//                     maxT = m_cgTimer[i][j];
//                     maxI = i;
//                     maxJ = j;
//                 }
//             }
//         }
//     }

//     if (CgQueue == 0 && m_cgTimer[maxI][maxJ] > 10)
//     {
//         m_cgStatus[maxI][0][maxJ] = CONGESTION;
//     }

// }

// void
// SwitchMmu::UpdateLruTimer()
// {
//     NS_LOG_FUNCTION(this);

//     for (uint32_t i = 0; i < m_nPorts; i++)
//     {
//         for (uint32_t j = 0; j < m_nQueuesPerPort; j++)
//         {
//             if (m_cgStatus[i][0][j] == BURST) {
//                 m_cgTimer[i][j] ++;
//             }
//         }
//     }

//     Simulator::Schedule(m_updateLruTimeWindow, &SwitchMmu::UpdateLruTimer, this);
// }

// SwitchMmu::QueueStatus
// SwitchMmu::GetTimerQueueStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
// {
//     NS_LOG_FUNCTION(this << port << qIndex << pri);

//     // Maybe Timer.

//     // For HW they just use it to classified Congestion or not.
//     return m_cgStatus[port][pri][qIndex];
// }

// SwitchMmu::QueueStatus
// SwitchMmu::GetQueueStatus(uint32_t port, uint32_t qIndex, uint32_t pri)
// {
//     NS_LOG_FUNCTION(this);
//     BmAlgorithm bm = m_bmAlgorithm;
//     SwitchMmu::QueueStatus status;

//     // BM Congestion Switch Here.
//     switch (bm)
//     {
//     case (HW):
//         status = GetHWCgStatus(port, qIndex, pri);
//         break;
//     case (TDT):
//         status = GetHWCgStatus(port, qIndex, pri);
//         break;
//     case (YSL):
//         status = GetTimerQueueStatus(port, qIndex, pri);
//         break;
//     default:
//         status = m_cgStatus[port][pri][qIndex];
//     }

//     return status;
// }


} // namespace ns3
