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

#include "traffic-manager.h"

#include "admission-control.h"
#include "credit-scheduler.h"
#include "dram-bundle.h"
#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "output-queue-manager.h"
#include "themis-fifo-queue.h"
#include "themis-virtual-output-queue.h"
#include "traffic-manager-config.h"
#include "virtual-output-queue-manager.h"

#include "ns3/boolean.h"
#include "ns3/callback.h"
#include "ns3/enum.h"
#include "ns3/ipv4-header.h"
#include "ns3/ipv4-queue-disc-item.h"
#include "ns3/log.h"
#include "ns3/object.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/string.h"
#include "ns3/uinteger.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace
{

bool
HbStallTraceEnabled()
{
    const char* value = std::getenv("HB_STALL_TRACE");
    return value && value[0] != '\0' && !(value[0] == '0' && value[1] == '\0');
}

bool
HbStallTraceNow()
{
    if (!HbStallTraceEnabled())
    {
        return false;
    }

    static const int64_t afterNs = []() {
        const char* value = std::getenv("HB_STALL_TRACE_AFTER_NS");
        return value ? std::strtoll(value, nullptr, 10) : 0;
    }();

    return ns3::Simulator::Now().GetNanoSeconds() >= afterNs;
}

} // namespace

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("TrafficManager");

NS_OBJECT_ENSURE_REGISTERED(TrafficManager);

TrafficManager::Stats::Stats()
    : nTotalArrivedPackets(0),
      nTotalArrivedBytes(0),
      nTotalBufferedPackets(0),
      nTotalBufferedBytes(0),
      nTotalSramBufferedPackets(0),
      nTotalSramBufferedBytes(0),
      nTotalDramBufferedPackets(0),
      nTotalDramBufferedBytes(0),
      nTotalDroppedPackets(0),
      nTotalDroppedBytes(0),
      nTotalSramDroppedPackets(0),
      nTotalSramDroppedBytes(0),
      nTotalDramDroppedPackets(0),
      nTotalDramDroppedBytes(0),
      nTotalAqmDroppedPackets(0),
      nTotalAqmDroppedBytes(0)
{
    NS_LOG_FUNCTION(this);
}

TypeId
TrafficManager::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::TrafficManager")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<TrafficManager>()
            .AddAttribute(
                "PortNum",
                "Number of ports",
                UintegerValue(TrafficManager::MAX_PORT_NUM),
                MakeUintegerAccessor(&TrafficManager::SetNPort, &TrafficManager::GetNPort),
                MakeUintegerChecker<uint32_t>(2, TrafficManager::MAX_PORT_NUM))
            .AddAttribute("TrafficClassNum",
                          "Number of traffic class",
                          UintegerValue(TrafficManager::MAX_TC_NUM),
                          MakeUintegerAccessor(&TrafficManager::SetNTrafficClass,
                                               &TrafficManager::GetNTrafficClass),
                          MakeUintegerChecker<uint32_t>(1, TrafficManager::MAX_TC_NUM))
            .AddTraceSource("PacketArrive",
                            "Router Reveice a packet",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketArrival),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("PacketEnqueue",
                            "Enqueue a packet to VOQ",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketEnqueued),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("PacketDequeue",
                            "Dequeue a packet from VOQ",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketDequeued),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("PacketDrop",
                            "Drop one packet before enqueue",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketDropped),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("PacketEvict",
                            "Evict a packet to dram",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketEvicted),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("PacketReadLatency",
                            "Dequeue a packet from output queue",
                            MakeTraceSourceAccessor(&TrafficManager::m_tracePacketReadLatency),
                            "ns3::TrafficManager::TracedCallback")
            .AddTraceSource("EgressBufferUsage",
                            "Trace Egress Buffer Usage",
                            MakeTraceSourceAccessor(&TrafficManager::m_traceEgressBufferUsage),
                            "ns3::TrafficManager::TracedCallback");

    return tid;
}

TrafficManager::TrafficManager()
{
    NS_LOG_FUNCTION(this);
}

TrafficManager::~TrafficManager()
{
    NS_LOG_FUNCTION(this);
}

bool
TrafficManager::ThemisSramRankComp::operator()(const Ptr<QueueDiscItem>& a,
                                               const Ptr<QueueDiscItem>& b) const
{
    return a->GetPacket()->GetRank() > b->GetPacket()->GetRank();
}

bool
TrafficManager::ThemisHbmRankComp::operator()(const Ptr<DramBundle>& a,
                                              const Ptr<DramBundle>& b) const
{
    return a->GetRank() < b->GetRank();
}

const TrafficManager::Stats&
TrafficManager::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

void
TrafficManager::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_themisSramIndex.clear();
    m_themisHbmIndex.clear();
    m_themisOpenDramBundle = nullptr;
    for (auto& state : m_themisPortwiseStates)
    {
        state.sramIndex.clear();
        state.hbmIndex.clear();
        state.openBundle = nullptr;
    }
    m_themisPortwiseStates.clear();
    m_themisReadbackBundles.clear();
    m_themisPendingHeadItems.clear();
    m_offChipBuffer = nullptr;
    m_onChipBuffer = nullptr;
    m_admissionControl = nullptr;
    m_evictionControl = nullptr;
    m_voqManager = nullptr;
    for (auto& oq_manager : m_oqManager)
    {
        oq_manager = nullptr;
    }
    Object::DoDispose();
}

void
TrafficManager::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    m_dropAlphaPerPriority = {8, 8, 4, 4, 4, 2, 2, 2};
    m_evictAlphaPerPriority = {4, 4, 2, 2, 2, 1, 1, 1};

    Ptr<OnChipBuffer> onChipBuffer = GetOnChipBuffer();
    NS_ASSERT_MSG(onChipBuffer, "TrafficManager::DoInitialize: on chip buffer not set");

    Ptr<OffChipBuffer> offChipBuffer = GetOffChipBuffer();
    if (m_config.UsesOffChipBuffer())
    {
        NS_ASSERT_MSG(offChipBuffer, "TrafficManager::DoInitialize: off chip buffer not set");
    }

    Ptr<AdmissionControl> admissionControl = GetAdmissionControl();
    NS_ASSERT_MSG(admissionControl, "TrafficManager::DoInitialize: admission control not set");

    Ptr<EvictionControl> evictionControl = GetEvictionControl();
    NS_ASSERT_MSG(evictionControl, "TrafficManager::DoInitialize: eviction control not set");

    Ptr<VirtualOutputQueueManager> voqManager = GetVOQManager();
    NS_ASSERT_MSG(voqManager, "TrafficManager::DoInitialize: voq manager not set");

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
    {
        for (uint32_t voqId = 0; voqId < voqManager->GetNVOQ(); ++voqId)
        {
            Ptr<ThemisVirtualOutputQueue> themisVq =
                DynamicCast<ThemisVirtualOutputQueue>(voqManager->GetInternalQueue(voqId));
            if (themisVq)
            {
                themisVq->SetHeadBundleReadRequestCallback(
                    MakeCallback(&TrafficManager::RequestThemisHeadBundleRead, this));
            }
        }
    }

    for (uint32_t port = 0; port < GetNPort(); port++)
    {
        Ptr<OutputQueueManager> oqManager = GetOQManager(port);
        NS_ASSERT_MSG(oqManager, "TrafficManager::DoInitialize: oq manager not set");
        oqManager->Initialize();
        if (offChipBuffer)
        {
            NS_ASSERT_MSG(
                oqManager->GetCreditSize() >= offChipBuffer->GetOffChipBufferSize(),
                "TrafficManager::DoInitialize: credit size should bigger than dram buffer size");
        }
    }

    for (uint32_t port = 0; port < GetNPort(); port++)
    {
        Ptr<ScheduleNode> creditScheduler = GetCreditScheduler(port);
        NS_ASSERT_MSG(creditScheduler, "TrafficManager::DoInitialize: credit scheduler not set");
        creditScheduler->Initialize();
    }

    Ptr<ScheduleNode> evictScheduler = GetEvictScheduler();
    NS_ASSERT_MSG(evictScheduler, "TrafficManager::DoInitialize: evict scheduler not set");
    evictScheduler->Initialize();

    Object::DoInitialize();
}

Ptr<ScheduleNode>
TrafficManager::GetCreditScheduler(uint32_t port) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(port < m_nPort, "VirtualOutputQueueManager::GetScheduler: port index overflow");
    return m_creditScheduler[port];
}

void
TrafficManager::AddCreditScheduler(Ptr<ScheduleNode> node)
{
    NS_LOG_FUNCTION(this);
    m_creditScheduler.emplace_back(node);
}

Ptr<ScheduleNode>
TrafficManager::GetEvictScheduler() const
{
    NS_LOG_FUNCTION(this);
    return m_evictScheduler;
}

void
TrafficManager::SetEvictScheduler(Ptr<ScheduleNode> node)
{
    NS_LOG_FUNCTION(this);
    m_evictScheduler = node;
}

void
TrafficManager::SetConfig(TrafficManagerConfig config)
{
    NS_LOG_FUNCTION(this);
    if (config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE &&
        config.dramTriggerMode == TrafficManagerConfig::DramTriggerMode::REACTIVE)
    {
        m_evictAlphaPerPriority.fill(1.0);
    }
    m_config = config;
}

const TrafficManagerConfig&
TrafficManager::GetConfig()
{
    NS_LOG_FUNCTION(this);
    return m_config;
}

void
TrafficManager::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this << nPort);
    m_nPort = nPort;
    m_themisPortBlocks.assign(nPort, ThemisPortBlockState{});
    m_themisPortwiseStates.assign(nPort, ThemisPortwiseState{});
    m_themisPortwiseNextPort = 0;
}

uint32_t
TrafficManager::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

bool
TrafficManager::IsThemisPortBlocked(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    NS_ASSERT_MSG(port < m_themisPortBlocks.size(),
                  "TrafficManager::IsThemisPortBlocked: port index overflow");
    return m_themisPortBlocks[port].blocked;
}

void
TrafficManager::BlockThemisPort(uint32_t port, uint32_t bundleId)
{
    NS_LOG_FUNCTION(this << port << bundleId);
    NS_ASSERT_MSG(port < m_themisPortBlocks.size(),
                  "TrafficManager::BlockThemisPort: port index overflow");

    ThemisPortBlockState& state = m_themisPortBlocks[port];
    if (state.blocked)
    {
        NS_ASSERT_MSG(state.bundleId == bundleId,
                      "TrafficManager::BlockThemisPort: port already blocked by another bundle");
        return;
    }

    state.blocked = true;
    state.bundleId = bundleId;
}

void
TrafficManager::UnblockThemisPort(uint32_t port, uint32_t bundleId)
{
    NS_LOG_FUNCTION(this << port << bundleId);
    NS_ASSERT_MSG(port < m_themisPortBlocks.size(),
                  "TrafficManager::UnblockThemisPort: port index overflow");

    ThemisPortBlockState& state = m_themisPortBlocks[port];
    NS_ASSERT_MSG(state.blocked, "TrafficManager::UnblockThemisPort: port is not blocked");
    NS_ASSERT_MSG(state.bundleId == bundleId,
                  "TrafficManager::UnblockThemisPort: port blocked by another bundle");

    state.blocked = false;
    state.bundleId = 0;
}

void
TrafficManager::SetNTrafficClass(uint32_t nTrafficClass)
{
    NS_LOG_FUNCTION(this << nTrafficClass);
    m_nTrafficClass = nTrafficClass;
}

uint32_t
TrafficManager::GetNTrafficClass() const
{
    NS_LOG_FUNCTION(this);
    return m_nTrafficClass;
}

void
TrafficManager::SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer)
{
    NS_LOG_FUNCTION(this);

    offChipBuffer->SetReadCompleteCallback(MakeCallback(&TrafficManager::ReadComplete, this));
    offChipBuffer->SetEvictCallback(MakeCallback(&TrafficManager::CheckEviction, this));
    offChipBuffer->SetThemisReadbackCompleteCallback(
        MakeCallback(&TrafficManager::OnThemisBundleReadComplete, this));

    m_offChipBuffer = offChipBuffer;
}

Ptr<OffChipBuffer>
TrafficManager::GetOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer;
}

void
TrafficManager::SetOnChipBuffer(Ptr<OnChipBuffer> onChipBuffer)
{
    NS_LOG_FUNCTION(this);
    onChipBuffer->SetReadCompleteCallback(MakeCallback(&TrafficManager::ReadComplete, this));
    m_onChipBuffer = onChipBuffer;
}

Ptr<OnChipBuffer>
TrafficManager::GetOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer;
}

void
TrafficManager::SetAdmissionControl(Ptr<AdmissionControl> admissionControl)
{
    NS_LOG_FUNCTION(this);
    m_admissionControl = admissionControl;
}

Ptr<AdmissionControl>
TrafficManager::GetAdmissionControl() const
{
    NS_LOG_FUNCTION(this);
    return m_admissionControl;
}

void
TrafficManager::SetEvictionControl(Ptr<EvictionControl> evictionControl)
{
    NS_LOG_FUNCTION(this);
    m_evictionControl = evictionControl;

    m_evictionControl->SetEvictCallback(MakeCallback(&TrafficManager::DoEvict, this));
}

Ptr<EvictionControl>
TrafficManager::GetEvictionControl() const
{
    NS_LOG_FUNCTION(this);
    return m_evictionControl;
}

void
TrafficManager::SetVOQManager(Ptr<VirtualOutputQueueManager> voqManager)
{
    NS_LOG_FUNCTION(this);
    m_voqManager = voqManager;
}

Ptr<VirtualOutputQueueManager>
TrafficManager::GetVOQManager() const
{
    NS_LOG_FUNCTION(this);
    return m_voqManager;
}

void
TrafficManager::SetOQManager(std::vector<Ptr<OutputQueueManager>> oqManager)
{
    NS_LOG_FUNCTION(this);
    m_oqManager = oqManager;
}

void
TrafficManager::AddOQManager(Ptr<OutputQueueManager> oqManager)
{
    NS_LOG_FUNCTION(this);

    oqManager->SetSendCreditCallback(MakeCallback(&TrafficManager::CreditReceived, this));

    oqManager->TraceConnectWithoutContext("EgressBufferUsage",
                                          MakeCallback(&TrafficManager::EgressBufferUsage, this));

    m_oqManager.emplace_back(oqManager);
}

const std::vector<Ptr<OutputQueueManager>>&
TrafficManager::GetOQManager() const
{
    NS_LOG_FUNCTION(this);
    return m_oqManager;
}

Ptr<OutputQueueManager>
TrafficManager::GetOQManager(size_t index) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(index < m_oqManager.size(), "SwitchMmu::GetOQManager: index out of range");
    return m_oqManager[index];
}

uint32_t
TrafficManager::GetOnChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetOnChipBufferSize();
}

uint32_t
TrafficManager::GetNFreeOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetNFreeOnChipBuffer();
}

uint32_t
TrafficManager::GetNAllocatedOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetNAllocatedOnChipBuffer();
}

uint32_t
TrafficManager::GetNTotalOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBuffer->GetNTotalOnChipBuffer();
}

uint32_t
TrafficManager::GetOffChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetOffChipBufferSize();
}

uint32_t
TrafficManager::GetNFreeOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNFreeOffChipBuffer();
}

uint32_t
TrafficManager::GetNAllocatedOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNAllocatedOffChipBuffer();
}

uint32_t
TrafficManager::GetNTotalOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNTotalOffChipBuffer();
}

uint32_t
TrafficManager::GetWcacheChunckSize() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetWcacheChunckSize();
}

uint32_t
TrafficManager::GetNTotalWcacheChunck() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNTotalWcacheChunck();
}

uint32_t
TrafficManager::GetNFreeWcacheCunck() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNFreeWcacheCunck();
}

uint32_t
TrafficManager::GetNAllocatedWcacheChunck() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBuffer->GetNAllocatedWcacheChunck();
}

uint64_t
TrafficManager::GetNTotalBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalBufferedPackets;
}

uint64_t
TrafficManager::GetNTotalBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalBufferedBytes;
}

uint64_t
TrafficManager::GetNTotalSramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalSramBufferedPackets;
}

uint64_t
TrafficManager::GetNTotalSramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalSramBufferedBytes;
}

uint64_t
TrafficManager::GetNTotalDramBufferedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDramBufferedPackets;
}

uint64_t
TrafficManager::GetNTotalDramBufferedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDramBufferedBytes;
}

uint64_t
TrafficManager::GetNTotalDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDroppedPackets;
}

uint64_t
TrafficManager::GetNTotalDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDroppedBytes;
}

uint64_t
TrafficManager::GetNTotalSramDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalSramDroppedPackets;
}

uint64_t
TrafficManager::GetNTotalSramDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalSramDroppedBytes;
}

uint64_t
TrafficManager::GetNTotalDramDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDramDroppedPackets;
}

uint64_t
TrafficManager::GetNTotalDramDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDramDroppedBytes;
}

uint64_t
TrafficManager::GetNTotalAqmDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalAqmDroppedPackets;
}

uint64_t
TrafficManager::GetNTotalAqmDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalAqmDroppedBytes;
}

uint64_t
TrafficManager::GetThemisHbmMinRank() const
{
    NS_LOG_FUNCTION(this);
    if (m_themisHbmIndex.empty())
    {
        return std::numeric_limits<uint64_t>::max();
    }

    return (*m_themisHbmIndex.begin())->GetRank();
}

bool
TrafficManager::IsThemisPortwise() const
{
    return m_config.themisVariant == TrafficManagerConfig::ThemisVariant::PORTWISE;
}

uint64_t
TrafficManager::GetThemisHbmMinRank(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    if (!IsThemisPortwise())
    {
        return GetThemisHbmMinRank();
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::GetThemisHbmMinRank: port index overflow");
    const ThemisHbmIndex& index = m_themisPortwiseStates[port].hbmIndex;
    if (index.empty())
    {
        return std::numeric_limits<uint64_t>::max();
    }

    return (*index.begin())->GetRank();
}

Ptr<DramBundle>
TrafficManager::GetThemisOpenDramBundle() const
{
    NS_LOG_FUNCTION(this);
    return m_themisOpenDramBundle;
}

Ptr<DramBundle>
TrafficManager::GetThemisOpenDramBundle(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    if (!IsThemisPortwise())
    {
        return GetThemisOpenDramBundle();
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::GetThemisOpenDramBundle: port index overflow");
    return m_themisPortwiseStates[port].openBundle;
}

bool
TrafficManager::ShouldStartThemisSwapOut() const
{
    NS_LOG_FUNCTION(this);

    if (m_config.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS)
    {
        return false;
    }

    uint64_t totalSramBytes =
        static_cast<uint64_t>(GetNTotalOnChipBuffer()) * GetOnChipBufferSize();
    if (totalSramBytes == 0 || m_stats.nTotalSramBufferedBytes * 100 <= totalSramBytes * 80)
    {
        return false;
    }

    if (m_offChipBuffer->GetNFreeOffChipBuffer() < 1)
    {
        return false;
    }

    uint32_t maxChunkNum = GetOffChipBufferSize() / GetWcacheChunckSize();
    if (m_offChipBuffer->GetNFreeWcacheCunck() < maxChunkNum)
    {
        return false;
    }

    for (const auto& item : m_themisSramIndex)
    {
        if (item->GetPacket()->GetLocation() != Packet::Location::SRAM)
        {
            continue;
        }
        if (m_themisPendingHeadItems.count(item) != 0)
        {
            continue;
        }

        uint32_t voqId =
            MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
        if (!m_voqManager->GetSramOnlyFlag(voqId))
        {
            return true;
        }
    }

    return false;
}

uint64_t
TrafficManager::GetThemisPortSramBufferOccupy(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    NS_ASSERT_MSG(port < GetNPort(),
                  "TrafficManager::GetThemisPortSramBufferOccupy: port index overflow");

    uint64_t occupy = 0;
    for (uint32_t tc = 0; tc < GetNTrafficClass(); ++tc)
    {
        occupy += m_voqManager->GetNSramBufferOccupy(MapVOQId(port, tc));
    }
    return occupy;
}

bool
TrafficManager::ShouldStartThemisSwapOut(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    if (!IsThemisPortwise())
    {
        return ShouldStartThemisSwapOut();
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::ShouldStartThemisSwapOut: port index overflow");
    uint64_t qp = GetThemisPortSramBufferOccupy(port);
    uint64_t freeSram = GetNFreeOnChipBuffer();
    if (static_cast<double>(qp) <= m_config.themisPortwiseSwapOutAlpha * freeSram ||
        m_offChipBuffer->GetNFreeOffChipBuffer() < 1)
    {
        return false;
    }

    uint32_t maxChunkNum = GetOffChipBufferSize() / GetWcacheChunckSize();
    if (m_offChipBuffer->GetNFreeWcacheCunck() < maxChunkNum)
    {
        return false;
    }

    for (const auto& item : m_themisPortwiseStates[port].sramIndex)
    {
        uint32_t voqId = MapVOQId(port, item->GetPacket()->GetTmTrafficClass());
        if (item->GetPacket()->GetLocation() == Packet::Location::SRAM &&
            m_themisPendingHeadItems.count(item) == 0 &&
            !m_voqManager->GetSramOnlyFlag(voqId))
        {
            return true;
        }
    }
    return false;
}

bool
TrafficManager::ShouldStartThemisSwapIn() const
{
    NS_LOG_FUNCTION(this);

    if (m_config.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS)
    {
        return false;
    }

    uint64_t totalSramBytes =
        static_cast<uint64_t>(GetNTotalOnChipBuffer()) * GetOnChipBufferSize();
    if (totalSramBytes == 0 || m_stats.nTotalSramBufferedBytes * 100 >= totalSramBytes * 50)
    {
        return false;
    }

    bool openCandidate = false;
    for (const auto& bundle : m_themisHbmIndex)
    {
        if (bundle == nullptr)
        {
            continue;
        }

        uint32_t bundleId = bundle->GetDramBundleId();
        if (m_themisReadbackBundles.count(bundleId))
        {
            continue;
        }

        if (bundle == m_themisOpenDramBundle)
        {
            openCandidate = true;
            continue;
        }

        return true;
    }

    return openCandidate;
}

bool
TrafficManager::ShouldStartThemisSwapIn(uint32_t port) const
{
    NS_LOG_FUNCTION(this << port);
    if (!IsThemisPortwise())
    {
        return ShouldStartThemisSwapIn();
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::ShouldStartThemisSwapIn: port index overflow");
    uint64_t qp = GetThemisPortSramBufferOccupy(port);
    uint64_t freeSram = GetNFreeOnChipBuffer();
    if (static_cast<double>(qp) >= m_config.themisPortwiseSwapInAlpha * freeSram)
    {
        return false;
    }

    const ThemisPortwiseState& state = m_themisPortwiseStates[port];
    bool openCandidate = false;
    for (const auto& bundle : state.hbmIndex)
    {
        if (bundle == nullptr || m_themisReadbackBundles.count(bundle->GetDramBundleId()))
        {
            continue;
        }
        if (bundle == state.openBundle)
        {
            openCandidate = true;
            continue;
        }
        return true;
    }
    return openCandidate;
}

bool
TrafficManager::ShouldStartThemisMigration() const
{
    NS_LOG_FUNCTION(this);
    if (!IsThemisPortwise())
    {
        return ShouldStartThemisSwapOut() || ShouldStartThemisSwapIn();
    }

    for (uint32_t port = 0; port < GetNPort(); ++port)
    {
        if (ShouldStartThemisSwapOut(port))
        {
            return true;
        }
    }
    for (uint32_t port = 0; port < GetNPort(); ++port)
    {
        if (ShouldStartThemisSwapIn(port))
        {
            return true;
        }
    }
    return false;
}

void
TrafficManager::CheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    // Count each packet once at the external ingress boundary, before admission can reject it.
    m_stats.nTotalArrivedPackets += 1;
    m_stats.nTotalArrivedBytes += item->GetSize();

    // do admission control
    AdmissionControl::AdmissionDecision decision = m_admissionControl->CheckAdmission(item);

    PacketAdmissionChecked(item, decision);
}

void
TrafficManager::PacketAdmissionChecked(Ptr<QueueDiscItem> item,
                                       AdmissionControl::AdmissionDecision decision)
{
    NS_LOG_FUNCTION(this);

    AdmissionControl::AdmissionCheckResult res = decision.result;
    AdmissionControl::DropClass dropClass = decision.dropClass;
    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = MapVOQId(port, tc);

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        res == AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM)
    {
        uint32_t wcacheChunckSize = GetWcacheChunckSize();
        uint32_t dramBufferSize = GetOffChipBufferSize();
        uint32_t maxChunckNum = dramBufferSize / wcacheChunckSize;
        uint32_t wcacheChunckOccupy = item->GetPacket()->GetWcacheChunckOccupy();

        Ptr<DramBundle> bundle = GetThemisOpenDramBundle(port);
        bool needNewBundle = (bundle == nullptr) ||
                             (wcacheChunckOccupy + bundle->GetWcacheChunckOccupy() > maxChunckNum);

        if (GetNFreeWcacheCunck() < wcacheChunckOccupy ||
            (needNewBundle && GetNFreeOffChipBuffer() < 1))
        {
            res = AdmissionControl::AdmissionCheckResult::DROP;
            dropClass = AdmissionControl::DropClass::DRAM;
        }
    }

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        res == AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM)
    {
        ThemisOverflowSelection selection = SelectThemisOverflowVictims({item});
        AdmissionControl::AdmissionCheckResult finalRes =
            selection.incomingDrops.empty() ? AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM
                                            : AdmissionControl::AdmissionCheckResult::DROP;
        m_tracePacketArrival(item, finalRes, GetObject<Node>());

        for (const auto& victim : selection.residentVictims)
        {
            DropThemisBufferedSramItem(victim);
        }

        if (!selection.incomingDrops.empty())
        {
            m_voqManager->DropBeforeEnqueue(item, voqId);
            PacketDropped(item, AdmissionControl::DropClass::SRAM);
            return;
        }

        m_onChipBuffer->Write(item);
        m_voqManager->Enqueue(item, voqId);
        PacketEnqueued(item);
        return;
    }

    // trace arrival
    m_tracePacketArrival(item, res, GetObject<Node>());

    if (res == AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM)
    {
        // enqueue to sram
        if (m_config.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS)
        {
            m_voqManager->SetDramBundle(voqId, nullptr); // close existing bundle
        }

        m_onChipBuffer->Write(item);
        m_voqManager->Enqueue(item, voqId);

        PacketEnqueued(item);
    }
    else if (res == AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM)
    {
        // enqueue to dram
        uint32_t wcacheChunckSize = GetWcacheChunckSize();
        uint32_t dramBufferSize = GetOffChipBufferSize();
        uint32_t maxChunckNum = dramBufferSize / wcacheChunckSize;

        uint32_t wcacheChunckOccupy = item->GetPacket()->GetWcacheChunckOccupy();
        Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
        NS_ASSERT_MSG(voq, "TrafficManager::PacketAdmissionChecked: can not get voq");

        if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
        {
            Ptr<DramBundle> bundle = GetThemisOpenDramBundle(port);
            bool needNewBundle =
                (bundle == nullptr) ||
                (wcacheChunckOccupy + bundle->GetWcacheChunckOccupy() > maxChunckNum);
            bool reinsertHbmBundle = needNewBundle;

            if (needNewBundle)
            {
                bundle = m_offChipBuffer->AllocDramBundle();
                NS_ASSERT_MSG(
                    bundle,
                    "TrafficManager::PacketAdmissionChecked: can not get themis dram bundle");
                bundle->SetCurrentSize(0);
                bundle->SetNextOffset(0);
                bundle->SetWcacheChunckOccupy(0);
                bundle->SetRank(item->GetPacket()->GetRank());
                SetThemisOpenDramBundle(port, bundle);
            }
            else if (item->GetPacket()->GetRank() < bundle->GetRank())
            {
                RemoveThemisHbmBundle(bundle);
                bundle->SetRank(item->GetPacket()->GetRank());
                reinsertHbmBundle = true;
            }

            item->GetPacket()->SetDramBundleId(bundle->GetDramBundleId());
            item->GetPacket()->SetDramBundleOffset(bundle->GetNextOffset());
            bundle->AddOneItem(item, wcacheChunckSize, wcacheChunckOccupy);

            if (reinsertHbmBundle)
            {
                InsertThemisHbmBundle(bundle, port);
            }

            voq->AttachDramBundle(bundle);
            m_offChipBuffer->MapChannelId(bundle);
            m_offChipBuffer->Write(item);
            m_voqManager->Enqueue(item, voqId);
            PacketEnqueued(item);

            if (bundle->GetWcacheChunckOccupy() >= maxChunckNum)
            {
                SetThemisOpenDramBundle(port, nullptr);
            }
        }
        else
        {
            Ptr<DramBundle> bundle = m_voqManager->GetDramBundle(voqId);

            if ((bundle == nullptr) ||
                (wcacheChunckOccupy + bundle->GetWcacheChunckOccupy() > maxChunckNum))
            {
                // alloc new bundle
                bundle = m_offChipBuffer->AllocDramBundle();
                NS_ASSERT_MSG(bundle,
                              "TrafficManager::PacketAdmissionChecked: can not get evict bundle");
                // m_voqManager->SetDramBundle(voqId, bundle);

                uint32_t dramBundleId = bundle->GetDramBundleId();
                uint32_t offset = bundle->GetNextOffset();
                item->GetPacket()->SetDramBundleId(dramBundleId);
                item->GetPacket()->SetDramBundleOffset(offset);

                bundle->AddOneItem(item, wcacheChunckSize, wcacheChunckOccupy);
                bundle->SetRank(item->GetPacket()->GetRank());
            }
            else
            {
                // reuse existing bundle
                uint32_t dramBundleId = bundle->GetDramBundleId();
                uint32_t offset = bundle->GetNextOffset();

                item->GetPacket()->SetDramBundleId(dramBundleId);
                item->GetPacket()->SetDramBundleOffset(offset);

                bundle->AddOneItem(item, wcacheChunckSize, wcacheChunckOccupy);
            }

            voq->AttachDramBundle(bundle);
            m_offChipBuffer->MapChannelId(bundle);

            m_offChipBuffer->Write(item);
            m_voqManager->Enqueue(item, voqId);

            PacketEnqueued(item);
        }
    }
    else
    {
        // drop this packet
        NS_ASSERT_MSG(dropClass != AdmissionControl::DropClass::NONE,
                      "TrafficManager::PacketAdmissionChecked: drop class must be explicit");
        m_voqManager->DropBeforeEnqueue(item, voqId);
        PacketDropped(item, dropClass);
    }
}

void
TrafficManager::PacketDropped(Ptr<QueueDiscItem> item, AdmissionControl::DropClass dropClass)
{
    NS_LOG_FUNCTION(this);

    // update statistic
    m_stats.nTotalDroppedBytes += item->GetSize();
    m_stats.nTotalDroppedPackets += 1;

    switch (dropClass)
    {
    case AdmissionControl::DropClass::SRAM:
        m_stats.nTotalSramDroppedBytes += item->GetSize();
        m_stats.nTotalSramDroppedPackets += 1;
        break;
    case AdmissionControl::DropClass::DRAM:
        m_stats.nTotalDramDroppedBytes += item->GetSize();
        m_stats.nTotalDramDroppedPackets += 1;
        break;
    case AdmissionControl::DropClass::AQM:
        m_stats.nTotalAqmDroppedBytes += item->GetSize();
        m_stats.nTotalAqmDroppedPackets += 1;
        break;
    case AdmissionControl::DropClass::NONE:
    default:
        NS_ASSERT_MSG(false, "TrafficManager::PacketDropped: drop class must be explicit");
        break;
    }

    NS_ASSERT_MSG(m_stats.nTotalDroppedBytes == m_stats.nTotalSramDroppedBytes +
                                                    m_stats.nTotalDramDroppedBytes +
                                                    m_stats.nTotalAqmDroppedBytes,
                  "TrafficManager::PacketDropped: dropped bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalDroppedPackets == m_stats.nTotalSramDroppedPackets +
                                                      m_stats.nTotalDramDroppedPackets +
                                                      m_stats.nTotalAqmDroppedPackets,
                  "TrafficManager::PacketDropped: dropped packets stats error");

    m_tracePacketDropped(GetObject<Node>());
}

void
TrafficManager::PacketEnqueued(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "packet enqueued" << std::endl;

    // update statistic
    if (item->GetPacket()->GetLocation() == Packet::Location::SRAM)
    {
        m_stats.nTotalSramBufferedBytes += item->GetSize();
        m_stats.nTotalSramBufferedPackets += 1;
    }
    else if (item->GetPacket()->GetLocation() == Packet::Location::DRAM)
    {
        m_stats.nTotalDramBufferedBytes += item->GetSize();
        m_stats.nTotalDramBufferedPackets += 1;
    }

    m_stats.nTotalBufferedBytes += item->GetSize();
    m_stats.nTotalBufferedPackets += 1;

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::PacketEnqueued: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::PacketEnqueued: buffered pkts stats error");

    m_tracePacketEnqueued(GetObject<Node>());

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        item->GetPacket()->GetLocation() == Packet::Location::SRAM)
    {
        InsertThemisSramItem(item);
    }

    uint32_t port = item->GetPacket()->GetTmDstPort();
    // send credit upon packet enqueue
    Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
    NS_ASSERT_MSG(oq_manager, "SwitchMmu::PacketEnqueued: cannot get oq manager");
    // std::cout << "send credit request" << std::endl;
    // if (port == 17 && item->GetPacket()->GetTmTrafficClass() == 0 && GetObject<Node>()->GetId()
    // == 16) {
    //     std::cout << Simulator::Now().GetSeconds() << " send credit request for port: " << port
    //     << ", credit remain: " << oq_manager->GetEgressBufferRemain() << std::endl;
    // }
    oq_manager->CreditRequest();

    // std::cout << "try evict voq" << std::endl;
    // check eviction
    CheckEviction();
}

void
TrafficManager::CreditReceived(uint32_t port, uint32_t& credit)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "credit received" << std::endl;
    // schedule one batch on receiving credits
    // if (port == 17 && GetObject<Node>()->GetId() == 16) {
    //     std::cout << Simulator::Now().GetSeconds() << " receive credit from port: " << port << ",
    //     credit: " << credit << std::endl;
    // }
    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        IsThemisPortBlocked(port))
    {
        return;
    }

    std::vector<Ptr<QueueDiscItem>> items;
    Ptr<ScheduleNode> scheduler = GetCreditScheduler(port);

    items.clear();
    uint32_t creditBefore = credit;
    // std::cout << "credit remain before: " << credit << std::endl;
    bool ok = scheduler->Schedule(credit, items);
    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] tm-credit-received"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds() << " port=" << port
                  << " credit_before=" << creditBefore << " credit_after=" << credit
                  << " schedule_ok=" << ok << " items=" << items.size();
        if (!items.empty())
        {
            std::cout << " first_uid=" << items.front()->GetPacket()->GetUid()
                      << " first_bundle=" << items.front()->GetPacket()->GetDramBundleId()
                      << " first_location="
                      << static_cast<uint32_t>(items.front()->GetPacket()->GetLocation());
        }
        std::cout << std::endl;
    }
    // std::cout << "credit remain after: " << credit << std::endl;
    if (ok && !items.empty())
    {
        // send to egress
        PacketDequeued(items);
    }
}

void
TrafficManager::PacketDequeued(std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "voq dequeued" << std::endl;

    NS_ASSERT_MSG(!items.empty(), "TrafficManager::PacketDequeued: items should not be empty");

    bool dequeue_dram = false;
    Ptr<DramBundle> dequeuedDramBundle = nullptr;

    for (auto& item : items)
    {
        if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
        {
            m_themisPendingHeadItems.erase(item);
        }

        if (item->GetPacket()->GetLocation() == Packet::Location::SRAM)
        {
            // dequeue from sram
            dequeue_dram = false;
            if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
            {
                RemoveThemisSramItem(item);
            }
            m_stats.nTotalSramBufferedBytes -= item->GetSize();
            m_stats.nTotalSramBufferedPackets -= 1;
        }
        else if (item->GetPacket()->GetLocation() == Packet::Location::DRAM)
        {
            // dequeue from dram
            dequeue_dram = true;
            if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
                dequeuedDramBundle == nullptr)
            {
                dequeuedDramBundle =
                    m_offChipBuffer->GetDramBundle(item->GetPacket()->GetDramBundleId());
                if (dequeuedDramBundle)
                {
                    RemoveThemisHbmBundle(dequeuedDramBundle);
                    if (IsThemisPortwise())
                    {
                        uint32_t bundlePort = GetThemisBundlePort(dequeuedDramBundle);
                        if (dequeuedDramBundle == GetThemisOpenDramBundle(bundlePort))
                        {
                            SetThemisOpenDramBundle(bundlePort, nullptr);
                        }
                    }
                    else if (dequeuedDramBundle == m_themisOpenDramBundle)
                    {
                        SetThemisOpenDramBundle(nullptr);
                    }
                }
            }
            m_stats.nTotalDramBufferedBytes -= item->GetSize();
            m_stats.nTotalDramBufferedPackets -= 1;
        }
        else
        {
            NS_ASSERT_MSG(false, "TrafficManager::PacketDequeued: location error");
        }

        m_stats.nTotalBufferedBytes -= item->GetSize();
        m_stats.nTotalBufferedPackets -= 1;

        NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                          m_stats.nTotalBufferedBytes,
                      "TrafficManager::PacketEnqueued: buffered bytes stats error");
        NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                          m_stats.nTotalBufferedPackets,
                      "TrafficManager::PacketEnqueued: buffered pkts stats error");

        m_tracePacketDequeued(GetObject<Node>());

        // send it to egress
        uint32_t port = item->GetPacket()->GetTmDstPort();
        Ptr<OutputQueueManager> oq_manager = GetOQManager(port);

        item->GetPacket()->SetTmReadComplete(false);
        item->GetPacket()->SetReadStart(Simulator::Now());

        oq_manager->Enqueue(item);

        // read from buffer
        if (!dequeue_dram)
        {
            m_onChipBuffer->Read(item);
        }
        else
        {
            m_offChipBuffer->Read(item);
        }
    }

    // check eviction
    CheckEviction();
}

void
TrafficManager::PacketEvicted(std::vector<Ptr<QueueDiscItem>>& items,
                              std::optional<uint64_t> bundleRank)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(!items.empty(), "TrafficManager::PacketEvicted: items should not be empty");
    // std::cout << "item size: " << items.size() << std::endl;

    // alloc dram bundle
    Ptr<DramBundle> bundle = m_offChipBuffer->AllocDramBundle();
    uint32_t dramBundleId = bundle->GetDramBundleId();
    // std::cout << "alloc bundle: " << dramBundleId << std::endl;
    uint32_t wcacheChunckSize = m_offChipBuffer->GetWcacheChunckSize();
    std::set<uint32_t> touchedPorts;
    std::optional<uint32_t> bundleVoqId;

    for (auto& item : items)
    {
        uint32_t offset = bundle->GetNextOffset();
        uint32_t occupy = item->GetPacket()->GetWcacheChunckOccupy();
        if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE ||
            (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::DT &&
             m_config.wcachePolicy == TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE))
        {
            uint32_t voqId =
                MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
            if (bundleRank.has_value())
            {
                NS_ASSERT_MSG(!bundleVoqId.has_value() || *bundleVoqId == voqId,
                              "TrafficManager::PacketEvicted: Ranked pushout bundle spans VOQs");
                bundleVoqId = voqId;
                item->GetPacket()->SetRank(*bundleRank);
                if (bundle->GetCurrentSize() == 0)
                {
                    bundle->SetRank(*bundleRank);
                }
            }
            else if (m_config.wcachePolicy == TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE)
            {
                uint64_t rank =
                    std::max(m_voqManager->GetLastRank(voqId), m_offChipBuffer->GetVirtualTime());
                item->GetPacket()->SetRank(rank);
                m_voqManager->SetLastRank(voqId, rank + m_voqManager->GetStep(voqId));
                if (bundle->GetCurrentSize() == 0)
                {
                    bundle->SetRank(rank);
                }
            }
            else
            {
                item->GetPacket()->SetRank(0);
                if (bundle->GetCurrentSize() == 0)
                {
                    bundle->SetRank(0);
                }
            }
        }
        uint32_t port = item->GetPacket()->GetTmDstPort();
        uint32_t tc = item->GetPacket()->GetTmTrafficClass();
        touchedPorts.insert(port);
        item->GetPacket()->SetDramBundleId(dramBundleId);
        item->GetPacket()->SetDramBundleOffset(offset);
        if (HbStallTraceNow())
        {
            std::cout << "[HB_STALL] tm-packet-evicted"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " uid=" << item->GetPacket()->GetUid() << " port=" << port << " tc=" << tc
                      << " voq=" << MapVOQId(port, tc) << " bundle=" << dramBundleId
                      << " offset=" << offset << " chunks=" << occupy << std::endl;
        }

        // add item to bundle
        bundle->AddOneItem(item, wcacheChunckSize, occupy);

        // alloc dram channel
        m_offChipBuffer->MapChannelId(bundle);

        m_stats.nTotalSramBufferedBytes -= item->GetSize();
        m_stats.nTotalSramBufferedPackets -= 1;
        m_stats.nTotalDramBufferedBytes += item->GetSize();
        m_stats.nTotalDramBufferedPackets += 1;

        // std::cout << "read from sram" << std::endl;
        m_onChipBuffer->Read(item, false);
        // std::cout << "write to dram" << std::endl;
        m_offChipBuffer->Write(item);

        // std::cout << "write to dram done" << std::endl;
        m_tracePacketEvicted(GetObject<Node>());
        // std::cout << "trace done" << std::endl;
    }

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::PacketEnqueued: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::PacketEnqueued: buffered pkts stats error");

    for (uint32_t port : touchedPorts)
    {
        Ptr<OutputQueueManager> oqManager = GetOQManager(port);
        if (oqManager)
        {
            if (HbStallTraceNow())
            {
                std::cout << "[HB_STALL] tm-evict-credit-request"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds() << " port=" << port
                          << " bundle=" << dramBundleId << std::endl;
            }
            oqManager->CreditRequest();
        }
    }
}

void
TrafficManager::ReadComplete(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    uint32_t port = item->GetPacket()->GetTmDstPort();
    NS_ASSERT_MSG(item->GetPacket()->GetReadStart() != Time(0),
                  "TrafficManager::ReadComplete: read start not set");
    item->GetPacket()->SetReadEnd(Simulator::Now());

    NS_ASSERT_MSG(!item->GetPacket()->GetTmReadComplete(),
                  "SwitchMmu::ReadComplete: packet has already been fetched");

    item->GetPacket()->SetTmReadComplete(true);
    item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] tm-read-complete-callback"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " uid=" << item->GetPacket()->GetUid() << " port=" << port
                  << " bundle=" << item->GetPacket()->GetDramBundleId()
                  << " read_start_ns=" << item->GetPacket()->GetReadStart().GetNanoSeconds()
                  << " read_end_ns=" << item->GetPacket()->GetReadEnd().GetNanoSeconds()
                  << std::endl;
    }

    m_tracePacketReadLatency(item, GetObject<Node>());

    // try to schedule from output queue
    Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
    oq_manager->Run();

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
    {
        CheckEviction();
    }
}

void
TrafficManager::CheckEviction()
{
    NS_LOG_FUNCTION(this);

    // check if need eviction
    // do evict if dram is enabled
    if (m_config.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY)
    {
        Simulator::ScheduleNow(&EvictionControl::CheckEviction, m_evictionControl);
    }
}

void
TrafficManager::DoEvict()
{
    NS_LOG_FUNCTION(this);
    // std::cout << "do evict" << std::endl;

    if (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
    {
        if (IsThemisPortwise())
        {
            for (uint32_t offset = 0; offset < GetNPort(); ++offset)
            {
                uint32_t port = (m_themisPortwiseNextPort + offset) % GetNPort();
                if (ShouldStartThemisSwapOut(port))
                {
                    StartThemisSwapOut(port);
                    m_themisPortwiseNextPort = (port + 1) % GetNPort();
                    return;
                }
            }
            for (uint32_t offset = 0; offset < GetNPort(); ++offset)
            {
                uint32_t port = (m_themisPortwiseNextPort + offset) % GetNPort();
                if (ShouldStartThemisSwapIn(port))
                {
                    StartThemisSwapIn(port);
                    m_themisPortwiseNextPort = (port + 1) % GetNPort();
                    return;
                }
            }
            return;
        }

        if (ShouldStartThemisSwapOut())
        {
            StartThemisSwapOut();
        }
        else if (ShouldStartThemisSwapIn())
        {
            StartThemisSwapIn();
        }
        return;
    }

    if ((m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE ||
         (m_config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::DT &&
          m_config.wcachePolicy == TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE)) &&
        m_config.bufferModel == TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM)
    {
        DoRankBasedPushout();
        return;
    }

    std::vector<Ptr<QueueDiscItem>> items;

    uint32_t dramBufferSize = m_offChipBuffer->GetOffChipBufferSize();
    uint32_t wcacheChunckSize = m_offChipBuffer->GetWcacheChunckSize();

    uint32_t maxChunckNum = dramBufferSize / wcacheChunckSize;

    Ptr<ScheduleNode> evictScheduler = GetEvictScheduler();
    NS_ASSERT_MSG(evictScheduler, "TrafficManager::DoEvict: cannot get evict scheduler");

    bool ok = evictScheduler->Schedule(wcacheChunckSize, maxChunckNum, items);

    if (ok)
    {
        // std::cout << "packet evicted" << std::endl;
        PacketEvicted(items);
    }
}

bool
TrafficManager::DoRankBasedPushout()
{
    NS_LOG_FUNCTION(this);

    const uint32_t dramBufferSize = m_offChipBuffer->GetOffChipBufferSize();
    const uint32_t wcacheChunckSize = m_offChipBuffer->GetWcacheChunckSize();
    const uint32_t maxChunckNum = dramBufferSize / wcacheChunckSize;
    const uint32_t wcacheChunckRemain = m_offChipBuffer->GetNFreeWcacheCunck();

    if (m_offChipBuffer->GetNFreeOffChipBuffer() < 1 || wcacheChunckRemain < maxChunckNum)
    {
        return false;
    }

    const uint64_t virtualTime = m_offChipBuffer->GetVirtualTime();
    uint64_t bestRank = std::numeric_limits<uint64_t>::max();
    Ptr<VirtualOutputQueue> bestVoq;
    uint32_t bestVoqId = 0;

    for (uint32_t voqId = 0; voqId < m_voqManager->GetNVOQ(); ++voqId)
    {
        if (m_voqManager->GetState(voqId) != VirtualOutputQueue::State::CONGEST ||
            m_voqManager->GetSramOnlyFlag(voqId))
        {
            continue;
        }

        Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
        if (voq->GetPrimaryQueue()->IsEmpty())
        {
            continue;
        }

        const uint64_t candidateRank = std::max(m_voqManager->GetLastRank(voqId), virtualTime);
        if (candidateRank < bestRank)
        {
            bestRank = candidateRank;
            bestVoq = voq;
            bestVoqId = voqId;
        }
    }

    if (!bestVoq)
    {
        return false;
    }

    const uint32_t wcacheChunckAlloc = m_offChipBuffer->GetNAllocatedWcacheChunck();
    if (wcacheChunckRemain <= wcacheChunckAlloc && bestRank > m_offChipBuffer->GetMedianRank())
    {
        return false;
    }

    std::vector<Ptr<QueueDiscItem>> items;
    if (!bestVoq->Evict(wcacheChunckSize, maxChunckNum, items))
    {
        return false;
    }

    PacketEvicted(items, bestRank);
    m_voqManager->SetLastRank(bestVoqId, bestRank + m_voqManager->GetStep(bestVoqId));
    return true;
}

void
TrafficManager::StartThemisSwapOut()
{
    StartThemisSwapOut(GetNPort());
}

void
TrafficManager::StartThemisSwapOut(uint32_t port)
{
    NS_LOG_FUNCTION(this << port);

    bool portScoped = IsThemisPortwise() && port < GetNPort();
    NS_ASSERT_MSG(!IsThemisPortwise() || portScoped,
                  "TrafficManager::StartThemisSwapOut: port index overflow");
    ThemisSramIndex& sramIndex =
        portScoped ? m_themisPortwiseStates[port].sramIndex : m_themisSramIndex;

    uint32_t wcacheChunckSize = GetWcacheChunckSize();
    uint32_t dramBufferSize = GetOffChipBufferSize();
    uint32_t maxChunckNum = dramBufferSize / wcacheChunckSize;

    Ptr<DramBundle> bundle = m_offChipBuffer->AllocDramBundle();
    NS_ASSERT_MSG(bundle, "TrafficManager::StartThemisSwapOut: can not alloc dram bundle");

    std::vector<Ptr<QueueDiscItem>> selectedItems;
    std::vector<uint32_t> selectedChunks;

    uint32_t totalChunck = 0;
    for (const auto& item : sramIndex)
    {
        if (item->GetPacket()->GetLocation() != Packet::Location::SRAM)
        {
            continue;
        }
        if (m_themisPendingHeadItems.count(item) != 0)
        {
            continue;
        }
        if (portScoped)
        {
            NS_ASSERT_MSG(item->GetPacket()->GetTmDstPort() == port,
                          "TrafficManager::StartThemisSwapOut: port index contains foreign item");
        }

        uint32_t voqId =
            MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
        if (m_voqManager->GetSramOnlyFlag(voqId))
        {
            continue;
        }

        uint32_t chunckOccupy = (item->GetSize() + wcacheChunckSize - 1) / wcacheChunckSize;
        if (totalChunck + chunckOccupy > maxChunckNum)
        {
            break;
        }

        selectedItems.emplace_back(item);
        selectedChunks.emplace_back(chunckOccupy);
        totalChunck += chunckOccupy;
    }

    if (selectedItems.empty())
    {
        m_offChipBuffer->FreeDramBundle(bundle);
        return;
    }

    bundle->SetCurrentSize(0);
    bundle->SetNextOffset(0);
    bundle->SetWcacheChunckOccupy(0);
    bundle->SetRank(selectedItems.front()->GetPacket()->GetRank());

    uint64_t bundleRank = selectedItems.front()->GetPacket()->GetRank();
    for (size_t i = 0; i < selectedItems.size(); ++i)
    {
        Ptr<QueueDiscItem> item = selectedItems[i];
        uint32_t chunckOccupy = selectedChunks[i];

        item->GetPacket()->SetWcacheChunckOccupy(chunckOccupy);
        item->GetPacket()->SetDramBundleId(bundle->GetDramBundleId());
        item->GetPacket()->SetDramBundleOffset(bundle->GetNextOffset());
        bundle->AddOneItem(item, wcacheChunckSize, chunckOccupy);
        bundleRank = std::min(bundleRank, item->GetPacket()->GetRank());
    }
    bundle->SetRank(bundleRank);

    m_offChipBuffer->MapChannelId(bundle);
    InsertThemisHbmBundle(bundle, selectedItems.front()->GetPacket()->GetTmDstPort());

    std::set<uint32_t> touchedVoqs;
    for (const auto& item : selectedItems)
    {
        uint32_t voqId =
            MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
        bool newDramBuffer = touchedVoqs.insert(voqId).second;

        bool removed = RemoveThemisSramItem(item);
        NS_ASSERT_MSG(removed, "TrafficManager::StartThemisSwapOut: SRAM index remove failed");

        Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
        NS_ASSERT_MSG(voq, "TrafficManager::StartThemisSwapOut: can not get voq");
        voq->MoveItemToDram(item, newDramBuffer);

        m_stats.nTotalSramBufferedBytes -= item->GetSize();
        m_stats.nTotalSramBufferedPackets -= 1;
        m_stats.nTotalDramBufferedBytes += item->GetSize();
        m_stats.nTotalDramBufferedPackets += 1;

        m_onChipBuffer->Read(item, false);
        item->GetPacket()->SetLocation(Packet::Location::DRAM);
        m_offChipBuffer->Write(item);
        m_tracePacketEvicted(GetObject<Node>());
    }

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::StartThemisSwapOut: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::StartThemisSwapOut: buffered pkts stats error");
}

void
TrafficManager::StartThemisSwapIn()
{
    StartThemisSwapIn(GetNPort());
}

void
TrafficManager::StartThemisSwapIn(uint32_t port)
{
    NS_LOG_FUNCTION(this << port);

    bool portScoped = IsThemisPortwise() && port < GetNPort();
    NS_ASSERT_MSG(!IsThemisPortwise() || portScoped,
                  "TrafficManager::StartThemisSwapIn: port index overflow");
    const ThemisHbmIndex& hbmIndex =
        portScoped ? m_themisPortwiseStates[port].hbmIndex : m_themisHbmIndex;
    Ptr<DramBundle> openBundle =
        portScoped ? m_themisPortwiseStates[port].openBundle : m_themisOpenDramBundle;

    bool openCandidate = false;
    for (const auto& bundle : hbmIndex)
    {
        if (bundle == nullptr)
        {
            continue;
        }

        uint32_t bundleId = bundle->GetDramBundleId();
        if (m_themisReadbackBundles.count(bundleId))
        {
            continue;
        }

        if (bundle == openBundle)
        {
            openCandidate = true;
            continue;
        }

        StartThemisBundleReadback(bundle, ThemisReadReason::LOW_WATERMARK_SWAP_IN, {});
        return;
    }

    if (!openCandidate)
    {
        return;
    }

    Ptr<DramBundle> bundle =
        portScoped ? SealThemisOpenDramBundle(port) : SealThemisOpenDramBundle();
    if (bundle != nullptr)
    {
        StartThemisBundleReadback(bundle, ThemisReadReason::LOW_WATERMARK_SWAP_IN, {});
    }
}

bool
TrafficManager::RequestThemisHeadBundleRead(Ptr<QueueDiscItem> head)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(head, "TrafficManager::RequestThemisHeadBundleRead: head should not be null");

    uint32_t bundleId = head->GetPacket()->GetDramBundleId();
    Ptr<DramBundle> bundle = m_offChipBuffer->GetDramBundle(bundleId);
    if (bundle == nullptr)
    {
        return false;
    }

    uint32_t port = head->GetPacket()->GetTmDstPort();
    auto inflight = m_themisReadbackBundles.find(bundleId);
    if (inflight != m_themisReadbackBundles.end())
    {
        inflight->second.waitingPorts.insert(port);
        inflight->second.protectedHeadItems.insert(head);
        m_themisPendingHeadItems.insert(head);
        BlockThemisPort(port, bundleId);
        return true;
    }

    if (bundle == GetThemisOpenDramBundle(port))
    {
        bundle = SealThemisOpenDramBundle(port);
        if (bundle == nullptr)
        {
            return false;
        }
        bundleId = bundle->GetDramBundleId();
    }

    bool started =
        StartThemisBundleReadback(bundle, ThemisReadReason::HEAD_DEQUEUE_READBACK, {port});
    if (started)
    {
        auto context = m_themisReadbackBundles.find(bundleId);
        NS_ASSERT_MSG(context != m_themisReadbackBundles.end(),
                      "TrafficManager::RequestThemisHeadBundleRead: readback context not found");
        context->second.protectedHeadItems.insert(head);
        m_themisPendingHeadItems.insert(head);
        BlockThemisPort(port, bundleId);
    }
    return started;
}

bool
TrafficManager::StartThemisBundleReadback(Ptr<DramBundle> bundle,
                                          ThemisReadReason reason,
                                          const std::set<uint32_t>& waitingPorts)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(bundle, "TrafficManager::StartThemisBundleReadback: bundle should not be null");

    uint32_t bundleId = bundle->GetDramBundleId();
    Ptr<DramBundle> openBundle = m_themisOpenDramBundle;
    if (IsThemisPortwise())
    {
        uint32_t port = GetThemisBundlePort(bundle);
        openBundle = GetThemisOpenDramBundle(port);
    }
    if (bundle == openBundle || m_themisReadbackBundles.count(bundleId))
    {
        return false;
    }

    RemoveThemisHbmBundle(bundle);

    ThemisReadbackContext ctx{reason, waitingPorts, {}};
    m_themisReadbackBundles[bundleId] = ctx;

    m_offChipBuffer->RegisterThemisReadbackBundle(bundleId);
    for (const auto& item : bundle->GetItems())
    {
        m_offChipBuffer->Read(item);
    }

    return true;
}

void
TrafficManager::OnThemisBundleReadComplete(Ptr<DramBundle> bundle,
                                           std::vector<Ptr<QueueDiscItem>> items)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(bundle, "TrafficManager::OnThemisBundleReadComplete: bundle should not be null");

    uint32_t bundleId = bundle->GetDramBundleId();
    auto ctxIt = m_themisReadbackBundles.find(bundleId);
    NS_ASSERT_MSG(ctxIt != m_themisReadbackBundles.end(),
                  "TrafficManager::OnThemisBundleReadComplete: bundle context not found");

    ThemisReadbackContext ctx = ctxIt->second;
    m_themisReadbackBundles.erase(ctxIt);

    for (auto& item : items)
    {
        uint32_t sramBufferOccupy =
            (item->GetSize() + GetOnChipBufferSize() - 1) / GetOnChipBufferSize();
        item->GetPacket()->SetSramBufferOccupy(sramBufferOccupy);
    }

    ThemisOverflowSelection selection = SelectThemisOverflowVictims(items, ctx.protectedHeadItems);
    for (const auto& victim : selection.residentVictims)
    {
        DropThemisBufferedSramItem(victim);
    }

    std::set<Ptr<QueueDiscItem>> incomingDrops(selection.incomingDrops.begin(),
                                               selection.incomingDrops.end());
    std::set<uint32_t> touchedVoqs;
    std::set<uint32_t> touchedPorts;
    for (auto& item : items)
    {
        uint32_t port = item->GetPacket()->GetTmDstPort();
        uint32_t tc = item->GetPacket()->GetTmTrafficClass();
        uint32_t voqId = MapVOQId(port, tc);
        Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
        NS_ASSERT_MSG(voq, "TrafficManager::OnThemisBundleReadComplete: can not get voq");

        bool removeDramBuffer = touchedVoqs.insert(voqId).second;
        if (incomingDrops.count(item))
        {
            DropThemisBufferedDramItem(item, bundle, removeDramBuffer);
            continue;
        }

        voq->MoveItemToSram(item, removeDramBuffer);
        touchedPorts.insert(port);
        if (voq->GetDramBundle() == bundle)
        {
            voq->SetDramBundle(nullptr);
        }

        item->GetPacket()->SetDramBundleId(0);
        item->GetPacket()->SetDramBundleOffset(0);
        item->GetPacket()->SetWcacheChunckOccupy(0);
        item->GetPacket()->SetLocation(Packet::Location::SRAM);
        m_onChipBuffer->Write(item);

        NS_ASSERT_MSG(m_stats.nTotalDramBufferedBytes >= item->GetSize(),
                      "TrafficManager::OnThemisBundleReadComplete: dram bytes underflow");
        NS_ASSERT_MSG(m_stats.nTotalDramBufferedPackets >= 1,
                      "TrafficManager::OnThemisBundleReadComplete: dram packets underflow");
        m_stats.nTotalDramBufferedBytes -= item->GetSize();
        m_stats.nTotalDramBufferedPackets -= 1;
        m_stats.nTotalSramBufferedBytes += item->GetSize();
        m_stats.nTotalSramBufferedPackets += 1;

        InsertThemisSramItem(item);
    }

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::OnThemisBundleReadComplete: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::OnThemisBundleReadComplete: buffered pkts stats error");

    for (uint32_t port : ctx.waitingPorts)
    {
        // A low-watermark swap-in can later become a head-dequeue dependency.
        // waitingPorts is the authoritative list of ports that must be unblocked
        // once this bundle finishes readback, regardless of the original reason.
        UnblockThemisPort(port, bundleId);
    }

    std::set<uint32_t> wakePorts = ctx.waitingPorts;
    wakePorts.insert(touchedPorts.begin(), touchedPorts.end());
    for (uint32_t port : wakePorts)
    {
        Ptr<OutputQueueManager> oqManager = GetOQManager(port);
        if (oqManager)
        {
            if (HbStallTraceNow())
            {
                std::cout << "[HB_STALL] themis-readback-credit-request"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds() << " port=" << port
                          << " bundle=" << bundleId
                          << " waiting=" << (ctx.waitingPorts.count(port) != 0)
                          << " touched=" << (touchedPorts.count(port) != 0) << std::endl;
            }
            oqManager->CreditRequest();
        }
    }

    if (IsThemisPortwise())
    {
        CheckEviction();
    }
}

TrafficManager::ThemisOverflowSelection
TrafficManager::SelectThemisOverflowVictims(
    const std::vector<Ptr<QueueDiscItem>>& incoming,
    const std::set<Ptr<QueueDiscItem>>& protectedIncoming) const
{
    NS_LOG_FUNCTION(this);

    ThemisOverflowSelection selection;
    if (incoming.empty())
    {
        return selection;
    }

    auto worseRank = [](const Ptr<QueueDiscItem>& lhs, const Ptr<QueueDiscItem>& rhs) {
        if (lhs->GetPacket()->GetRank() != rhs->GetPacket()->GetRank())
        {
            return lhs->GetPacket()->GetRank() > rhs->GetPacket()->GetRank();
        }
        return lhs < rhs;
    };

    std::vector<Ptr<QueueDiscItem>> incomingSorted;
    incomingSorted.reserve(incoming.size());
    for (const auto& item : incoming)
    {
        if (!protectedIncoming.count(item))
        {
            incomingSorted.push_back(item);
        }
    }
    std::sort(incomingSorted.begin(), incomingSorted.end(), worseRank);

    uint32_t projectedBuffers = GetNAllocatedOnChipBuffer();
    for (const auto& item : incoming)
    {
        projectedBuffers += item->GetPacket()->GetSramBufferOccupy();
    }

    uint32_t totalBuffers = GetNTotalOnChipBuffer();
    auto residentIt = m_themisSramIndex.begin();
    std::size_t incomingIndex = 0;

    while (projectedBuffers > totalBuffers)
    {
        while (residentIt != m_themisSramIndex.end() &&
               ((*residentIt)->GetPacket()->GetLocation() != Packet::Location::SRAM ||
                m_themisPendingHeadItems.count(*residentIt) != 0))
        {
            ++residentIt;
        }

        Ptr<QueueDiscItem> residentVictim =
            (residentIt != m_themisSramIndex.end()) ? *residentIt : nullptr;
        Ptr<QueueDiscItem> incomingVictim =
            (incomingIndex < incomingSorted.size()) ? incomingSorted[incomingIndex] : nullptr;

        NS_ASSERT_MSG(residentVictim || incomingVictim,
                      "TrafficManager::SelectThemisOverflowVictims: no victim available");

        bool dropIncoming = false;
        if (residentVictim == nullptr)
        {
            dropIncoming = true;
        }
        else if (incomingVictim == nullptr)
        {
            dropIncoming = false;
        }
        else
        {
            uint64_t incomingRank = incomingVictim->GetPacket()->GetRank();
            uint64_t residentRank = residentVictim->GetPacket()->GetRank();
            dropIncoming = incomingRank >= residentRank;
        }

        Ptr<QueueDiscItem> victim = dropIncoming ? incomingVictim : residentVictim;
        uint32_t victimBuffers = victim->GetPacket()->GetSramBufferOccupy();
        NS_ASSERT_MSG(projectedBuffers >= victimBuffers,
                      "TrafficManager::SelectThemisOverflowVictims: projected buffers underflow");
        projectedBuffers -= victimBuffers;

        if (dropIncoming)
        {
            selection.incomingDrops.push_back(incomingVictim);
            ++incomingIndex;
        }
        else
        {
            selection.residentVictims.push_back(residentVictim);
            ++residentIt;
        }
    }

    return selection;
}

void
TrafficManager::DropThemisBufferedSramItem(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item, "TrafficManager::DropThemisBufferedSramItem: item should not be null");
    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::SRAM,
                  "TrafficManager::DropThemisBufferedSramItem: packet location error");

    uint32_t voqId =
        MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
    Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
    NS_ASSERT_MSG(voq, "TrafficManager::DropThemisBufferedSramItem: can not get voq");

    Ptr<ThemisFifoQueue> queue = DynamicCast<ThemisFifoQueue>(voq->GetPrimaryQueue());
    NS_ASSERT_MSG(queue, "TrafficManager::DropThemisBufferedSramItem: themis fifo queue not found");
    bool removedFromSramIndex = RemoveThemisSramItem(item);
    NS_ASSERT_MSG(removedFromSramIndex,
                  "TrafficManager::DropThemisBufferedSramItem: sram index remove failed");
    Ptr<QueueDiscItem> removedItem = queue->RemoveItem(item);
    NS_ASSERT_MSG(removedItem == item,
                  "TrafficManager::DropThemisBufferedSramItem: voq remove failed");

    voq->DropBufferedSramItem(item);
    m_onChipBuffer->Read(item, false);

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes >= item->GetSize(),
                  "TrafficManager::DropThemisBufferedSramItem: sram bytes underflow");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets >= 1,
                  "TrafficManager::DropThemisBufferedSramItem: sram packets underflow");
    NS_ASSERT_MSG(m_stats.nTotalBufferedBytes >= item->GetSize(),
                  "TrafficManager::DropThemisBufferedSramItem: total bytes underflow");
    NS_ASSERT_MSG(m_stats.nTotalBufferedPackets >= 1,
                  "TrafficManager::DropThemisBufferedSramItem: total packets underflow");
    m_stats.nTotalSramBufferedBytes -= item->GetSize();
    m_stats.nTotalSramBufferedPackets -= 1;
    m_stats.nTotalBufferedBytes -= item->GetSize();
    m_stats.nTotalBufferedPackets -= 1;

    PacketDropped(item, AdmissionControl::DropClass::SRAM);

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::DropThemisBufferedSramItem: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::DropThemisBufferedSramItem: buffered pkts stats error");
}

void
TrafficManager::DropThemisBufferedDramItem(Ptr<QueueDiscItem> item,
                                           Ptr<DramBundle> bundle,
                                           bool removeDramBuffer)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item, "TrafficManager::DropThemisBufferedDramItem: item should not be null");
    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::DRAM,
                  "TrafficManager::DropThemisBufferedDramItem: packet location error");

    uint32_t voqId =
        MapVOQId(item->GetPacket()->GetTmDstPort(), item->GetPacket()->GetTmTrafficClass());
    Ptr<VirtualOutputQueue> voq = m_voqManager->GetInternalQueue(voqId);
    NS_ASSERT_MSG(voq, "TrafficManager::DropThemisBufferedDramItem: can not get voq");

    Ptr<ThemisFifoQueue> queue = DynamicCast<ThemisFifoQueue>(voq->GetPrimaryQueue());
    NS_ASSERT_MSG(queue, "TrafficManager::DropThemisBufferedDramItem: themis fifo queue not found");
    Ptr<QueueDiscItem> removedItem = queue->RemoveItem(item);
    NS_ASSERT_MSG(removedItem == item,
                  "TrafficManager::DropThemisBufferedDramItem: voq remove failed");

    voq->DropBufferedDramItem(item, removeDramBuffer);
    if (voq->GetDramBundle() == bundle)
    {
        voq->SetDramBundle(nullptr);
    }

    item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
    item->GetPacket()->SetDramBundleId(0);
    item->GetPacket()->SetDramBundleOffset(0);
    item->GetPacket()->SetWcacheChunckOccupy(0);
    item->GetPacket()->SetSramBufferOccupy(0);

    NS_ASSERT_MSG(m_stats.nTotalDramBufferedBytes >= item->GetSize(),
                  "TrafficManager::DropThemisBufferedDramItem: dram bytes underflow");
    NS_ASSERT_MSG(m_stats.nTotalDramBufferedPackets >= 1,
                  "TrafficManager::DropThemisBufferedDramItem: dram packets underflow");
    NS_ASSERT_MSG(m_stats.nTotalBufferedBytes >= item->GetSize(),
                  "TrafficManager::DropThemisBufferedDramItem: total bytes underflow");
    NS_ASSERT_MSG(m_stats.nTotalBufferedPackets >= 1,
                  "TrafficManager::DropThemisBufferedDramItem: total packets underflow");
    m_stats.nTotalDramBufferedBytes -= item->GetSize();
    m_stats.nTotalDramBufferedPackets -= 1;
    m_stats.nTotalBufferedBytes -= item->GetSize();
    m_stats.nTotalBufferedPackets -= 1;

    PacketDropped(item, AdmissionControl::DropClass::DRAM);

    NS_ASSERT_MSG(m_stats.nTotalSramBufferedBytes + m_stats.nTotalDramBufferedBytes ==
                      m_stats.nTotalBufferedBytes,
                  "TrafficManager::DropThemisBufferedDramItem: buffered bytes stats error");
    NS_ASSERT_MSG(m_stats.nTotalSramBufferedPackets + m_stats.nTotalDramBufferedPackets ==
                      m_stats.nTotalBufferedPackets,
                  "TrafficManager::DropThemisBufferedDramItem: buffered pkts stats error");
}

uint32_t
TrafficManager::GetThemisBundleSramBufferOccupy(Ptr<DramBundle> bundle) const
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(bundle,
                  "TrafficManager::GetThemisBundleSramBufferOccupy: bundle should not be null");

    uint32_t total = 0;
    uint32_t onChipBufferSize = GetOnChipBufferSize();
    for (const auto& item : bundle->GetItems())
    {
        total += (item->GetSize() + onChipBufferSize - 1) / onChipBufferSize;
    }

    return total;
}

void
TrafficManager::InsertThemisSramItem(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_themisSramIndex.insert(item);
    if (IsThemisPortwise())
    {
        uint32_t port = item->GetPacket()->GetTmDstPort();
        NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                      "TrafficManager::InsertThemisSramItem: port index overflow");
        m_themisPortwiseStates[port].sramIndex.insert(item);
    }
}

bool
TrafficManager::RemoveThemisSramItem(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    bool removed = false;
    for (auto it = m_themisSramIndex.begin(); it != m_themisSramIndex.end(); ++it)
    {
        if (*it == item)
        {
            m_themisSramIndex.erase(it);
            removed = true;
            break;
        }
    }

    if (IsThemisPortwise())
    {
        uint32_t port = item->GetPacket()->GetTmDstPort();
        NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                      "TrafficManager::RemoveThemisSramItem: port index overflow");
        ThemisSramIndex& index = m_themisPortwiseStates[port].sramIndex;
        bool portRemoved = false;
        for (auto it = index.begin(); it != index.end(); ++it)
        {
            if (*it == item)
            {
                index.erase(it);
                portRemoved = true;
                break;
            }
        }
        NS_ASSERT_MSG(portRemoved == removed,
                      "TrafficManager::RemoveThemisSramItem: index state mismatch");
    }
    return removed;
}

uint32_t
TrafficManager::GetThemisBundlePort(Ptr<DramBundle> bundle) const
{
    NS_ASSERT_MSG(bundle && !bundle->GetItems().empty(),
                  "TrafficManager::GetThemisBundlePort: empty bundle");
    uint32_t port = bundle->GetItems().front()->GetPacket()->GetTmDstPort();
    for (const auto& item : bundle->GetItems())
    {
        NS_ASSERT_MSG(item->GetPacket()->GetTmDstPort() == port,
                      "TrafficManager::GetThemisBundlePort: bundle spans ports");
    }
    return port;
}

void
TrafficManager::InsertThemisHbmBundle(Ptr<DramBundle> bundle, uint32_t port)
{
    NS_LOG_FUNCTION(this << bundle << port);
    NS_ASSERT_MSG(bundle, "TrafficManager::InsertThemisHbmBundle: bundle should not be null");
    m_themisHbmIndex.insert(bundle);
    if (IsThemisPortwise())
    {
        NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                      "TrafficManager::InsertThemisHbmBundle: port index overflow");
        NS_ASSERT_MSG(GetThemisBundlePort(bundle) == port,
                      "TrafficManager::InsertThemisHbmBundle: bundle port mismatch");
        m_themisPortwiseStates[port].hbmIndex.insert(bundle);
    }
}

bool
TrafficManager::RemoveThemisHbmBundle(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    bool removed = false;
    for (auto it = m_themisHbmIndex.begin(); it != m_themisHbmIndex.end(); ++it)
    {
        if (*it == bundle)
        {
            m_themisHbmIndex.erase(it);
            removed = true;
            break;
        }
    }

    if (IsThemisPortwise())
    {
        uint32_t port = GetThemisBundlePort(bundle);
        NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                      "TrafficManager::RemoveThemisHbmBundle: port index overflow");
        ThemisHbmIndex& index = m_themisPortwiseStates[port].hbmIndex;
        bool portRemoved = false;
        for (auto it = index.begin(); it != index.end(); ++it)
        {
            if (*it == bundle)
            {
                index.erase(it);
                portRemoved = true;
                break;
            }
        }
        NS_ASSERT_MSG(portRemoved == removed,
                      "TrafficManager::RemoveThemisHbmBundle: index state mismatch");
    }
    return removed;
}

Ptr<DramBundle>
TrafficManager::SealThemisOpenDramBundle()
{
    NS_LOG_FUNCTION(this);

    Ptr<DramBundle> bundle = m_themisOpenDramBundle;
    m_themisOpenDramBundle = nullptr;

    if (bundle == nullptr)
    {
        return nullptr;
    }

    if (bundle->GetItems().empty())
    {
        RemoveThemisHbmBundle(bundle);
        return nullptr;
    }

    return bundle;
}

Ptr<DramBundle>
TrafficManager::SealThemisOpenDramBundle(uint32_t port)
{
    NS_LOG_FUNCTION(this << port);
    if (!IsThemisPortwise())
    {
        return SealThemisOpenDramBundle();
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::SealThemisOpenDramBundle: port index overflow");
    Ptr<DramBundle> bundle = m_themisPortwiseStates[port].openBundle;
    m_themisPortwiseStates[port].openBundle = nullptr;
    if (bundle == nullptr)
    {
        return nullptr;
    }
    if (bundle->GetItems().empty())
    {
        RemoveThemisHbmBundle(bundle);
        return nullptr;
    }
    NS_ASSERT_MSG(GetThemisBundlePort(bundle) == port,
                  "TrafficManager::SealThemisOpenDramBundle: bundle port mismatch");
    return bundle;
}

void
TrafficManager::SetThemisOpenDramBundle(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    m_themisOpenDramBundle = bundle;
}

void
TrafficManager::SetThemisOpenDramBundle(uint32_t port, Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this << port << bundle);
    if (!IsThemisPortwise())
    {
        SetThemisOpenDramBundle(bundle);
        return;
    }

    NS_ASSERT_MSG(port < m_themisPortwiseStates.size(),
                  "TrafficManager::SetThemisOpenDramBundle: port index overflow");
    if (bundle)
    {
        NS_ASSERT_MSG(bundle->GetItems().empty() || GetThemisBundlePort(bundle) == port,
                      "TrafficManager::SetThemisOpenDramBundle: bundle port mismatch");
    }
    m_themisPortwiseStates[port].openBundle = bundle;
}

void
TrafficManager::SetPriorityDTEvictAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_evictAlphaPerPriority[prio] = alpha;
}

double
TrafficManager::GetPriorityDTEvictAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_evictAlphaPerPriority[prio];
}

void
TrafficManager::SetPriorityDTDropAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_dropAlphaPerPriority[prio] = alpha;
}

double
TrafficManager::GetPriorityDTDropAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_dropAlphaPerPriority[prio];
}

uint32_t
TrafficManager::MapVOQId(uint32_t port, uint32_t tc) const
{
    NS_LOG_FUNCTION(this);
    return port * m_nTrafficClass + tc;
}

uint32_t
TrafficManager::MapVOQPort(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    return id / m_nTrafficClass;
}

uint32_t
TrafficManager::MapVOQTC(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    return id % m_nTrafficClass;
}

void
TrafficManager::EgressBufferUsage(uint32_t port)
{
    NS_LOG_FUNCTION(this);
    m_traceEgressBufferUsage(port, GetObject<Node>());
}

} // namespace ns3
