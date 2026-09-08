#include "virtual-output-queue.h"
#include "dram-bundle.h"

#include "ns3/packet.h"
#include "ns3/simulator.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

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
NS_LOG_COMPONENT_DEFINE("VirtualOutputQueue");

NS_OBJECT_ENSURE_REGISTERED(VirtualOutputQueue);

VirtualOutputQueue::Stats::Stats()
    : nSramTotalBytes(0),
    nTotalBytes(0),
    nSramTotalPackets(0),
    nTotalPackets(0),
    nSramBufferOccupy(0),
    nDramBufferOccupy(0),
    nTotalDroppedPackets(0),
    nTotalDroppedBytes(0),
    nAverageTotalBytes(0),
    nTotalEnqueuedBytes(0),
    nTotalEnqueuedPackets(0),
    nTotalDequeuedBytes(0),
    nTotalDequeuedPackets(0),
    nSramUniqueDequeuedPackets(0),
    nDramUniqueDequeuedPackets(0),
    nTotalArrivalBytes(0),
    nTotalArrivalPackets(0),
    nPeriodDequeuedBytes(0),
    nPeriodArrivalBytes(0),
    lastRank(0),
    step(0)
{
    NS_LOG_FUNCTION(this);
}

uint64_t
VirtualOutputQueue::GetNSramTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nSramTotalBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalBytes;
}

uint64_t
VirtualOutputQueue::GetNDramTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalBytes - m_stats.nSramTotalBytes;
}

uint64_t
VirtualOutputQueue::GetNSramTotalPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nSramTotalPackets;
}

uint64_t
VirtualOutputQueue::GetNTotalPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalPackets;
}

uint64_t
VirtualOutputQueue::GetNDramTotalPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalPackets - m_stats.nSramTotalPackets;
}

uint64_t
VirtualOutputQueue::GetNSramBufferOccupy() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nSramBufferOccupy;
}

uint64_t
VirtualOutputQueue::GetNDramBufferOccupy() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nDramBufferOccupy;
}

uint64_t
VirtualOutputQueue::GetNTotalDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDroppedBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDroppedPackets;
}

uint64_t
VirtualOutputQueue::GetAverageTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nAverageTotalBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalEnqueuedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalEnqueuedBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalEnqueuedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalEnqueuedPackets;
}

uint64_t
VirtualOutputQueue::GetNTotalDequeuedBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDequeuedBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalDequeuedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalDequeuedPackets;
}

uint64_t
VirtualOutputQueue::GetNSramUniqueDequeuedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nSramUniqueDequeuedPackets;
}

uint64_t
VirtualOutputQueue::GetNDramUniqueDequeuedPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nDramUniqueDequeuedPackets;
}

double
VirtualOutputQueue::GetSramHitRate() const
{
    NS_LOG_FUNCTION(this);

    uint64_t sramDequeued = m_stats.nSramUniqueDequeuedPackets;
    uint64_t dramDequeued = m_stats.nDramUniqueDequeuedPackets;
    uint64_t totalDequeued = sramDequeued + dramDequeued;
    if (totalDequeued == 0)
    {
        return 0.0;
    }
    return static_cast<double>(sramDequeued) / static_cast<double>(totalDequeued);
}

uint64_t
VirtualOutputQueue::GetNTotalArrivalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalArrivalBytes;
}

uint64_t
VirtualOutputQueue::GetNTotalArrivalPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalArrivalPackets;
}

uint64_t
VirtualOutputQueue::GetNPeriodDequeudBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nPeriodDequeuedBytes;
}

uint64_t
VirtualOutputQueue::GetNPeriodArrivalBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nPeriodArrivalBytes;
}

TypeId 
VirtualOutputQueue::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::VirtualOutputQueue")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddTraceSource("PacketEnqueue",
                            "Enqueue a packet to a VOQ",
                            MakeTraceSourceAccessor(&VirtualOutputQueue::m_tracePacketEnqueued),
                            "ns3::VirtualOutputQueue::TracedCallback")
            .AddTraceSource("PacketDequeue",
                            "Dequeue a packet from a VOQ",
                            MakeTraceSourceAccessor(&VirtualOutputQueue::m_tracePacketDequeued),
                            "ns3::VirtualOutputQueue::TracedCallback")
            .AddTraceSource("PacketDrop",
                            "Drop one packet before enqueue",
                            MakeTraceSourceAccessor(&VirtualOutputQueue::m_tracePacketDropped),
                            "ns3::VirtualOutputQueue::TracedCallback")
            .AddTraceSource("PacketEvict",
                            "Evict a packet to dram",
                            MakeTraceSourceAccessor(&VirtualOutputQueue::m_tracePacketEvicted),
                            "ns3::VirtualOutputQueue::TracedCallback")
        ;

    return tid;
}

void
VirtualOutputQueue::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    bool ok = CheckConfig();
    NS_ASSERT_MSG(ok, "VirtualOutputQueue::DoInitialize: config error");

    Object::DoInitialize();
}

void
VirtualOutputQueue::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_primaryQueue = nullptr;
    Object::DoDispose();
}

VirtualOutputQueue::VirtualOutputQueue()
    : m_id(0),
    m_maxQueueSize(VirtualOutputQueue::DEFAULT_MAX_QUEUE_SIZE),
    m_averageFactor(VirtualOutputQueue::DEFAULT_AVERAGE_FACTOR),
    m_sramOnly(false),
    m_state(DEFAULT_STATE),
    m_evictHighTh(VirtualOutputQueue::DEFAULT_EVICT_HIGH_TH),
    m_evictLowTh(VirtualOutputQueue::DEFAULT_EVICT_LOW_TH)
{
    NS_LOG_FUNCTION(this);
}

VirtualOutputQueue::~VirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

const VirtualOutputQueue::Stats&
VirtualOutputQueue::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

void
VirtualOutputQueue::SetId(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_id = id;
}

uint32_t
VirtualOutputQueue::GetId() const
{
    NS_LOG_FUNCTION(this);
    return m_id;
}

void
VirtualOutputQueue::SetState(State state)
{
    NS_LOG_FUNCTION(this);
    m_state = state;
}

VirtualOutputQueue::State
VirtualOutputQueue::GetState() const
{
    NS_LOG_FUNCTION(this);
    return m_state;
}

void 
VirtualOutputQueue::SetMaxQueueSize(uint64_t size)
{
    NS_LOG_FUNCTION(this);
    m_maxQueueSize = size;
}

uint64_t 
VirtualOutputQueue::GetMaxQueueSize() const
{
    NS_LOG_FUNCTION(this);
    return m_maxQueueSize;
}

void 
VirtualOutputQueue::SetAverageFactor(double factor)
{
    NS_LOG_FUNCTION(this);
    m_averageFactor = factor;
}

double 
VirtualOutputQueue::GetAverageFactor() const
{
    NS_LOG_FUNCTION(this);
    return m_averageFactor;
}

void 
VirtualOutputQueue::SetSramOnlyFlag(bool flag)
{
    NS_LOG_FUNCTION(this);
    m_sramOnly = flag;
}

bool 
VirtualOutputQueue::GetSramOnlyFlag() const
{
    NS_LOG_FUNCTION(this);
    return m_sramOnly;
}

void 
VirtualOutputQueue::SetEvictHighTh(uint64_t th)
{
    NS_LOG_FUNCTION(this);
    m_evictHighTh = th;
}

uint64_t 
VirtualOutputQueue::GetEvictHighTh()
{
    return m_evictHighTh;
}

void 
VirtualOutputQueue::SetEvictLowTh(uint64_t th)
{
    NS_LOG_FUNCTION(this);
    m_evictLowTh = th;
}

uint64_t 
VirtualOutputQueue::GetEvictLowTh()
{
    NS_LOG_FUNCTION(this);
    return m_evictLowTh;
}

void
VirtualOutputQueue::SetPrimaryQueue(Ptr<InternalQueue> queue)
{
    NS_LOG_FUNCTION(this);
    m_primaryQueue = queue;
}

Ptr<VirtualOutputQueue::InternalQueue>
VirtualOutputQueue::GetPrimaryQueue() const
{
    NS_LOG_FUNCTION(this);
    return m_primaryQueue;
}

void
VirtualOutputQueue::DropBeforeEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    m_stats.nTotalDroppedBytes += item->GetSize();
    m_stats.nTotalDroppedPackets += 1;
    
    m_stats.nTotalArrivalBytes += item->GetSize();
    m_stats.nTotalArrivalPackets += 1;
    
    m_stats.nPeriodArrivalBytes += item->GetSize();

    m_tracePacketDropped(GetId());
}

void
VirtualOutputQueue::DropBufferedSramItem(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::SRAM,
                  "VirtualOutputQueue::DropBufferedSramItem: packet location error");
    NS_ASSERT_MSG(m_stats.nTotalBytes >= item->GetSize(),
                  "VirtualOutputQueue::DropBufferedSramItem: voq total bytes error");
    NS_ASSERT_MSG(m_stats.nTotalPackets >= 1,
                  "VirtualOutputQueue::DropBufferedSramItem: voq total pkts error");
    NS_ASSERT_MSG(m_stats.nSramTotalBytes >= item->GetSize(),
                  "VirtualOutputQueue::DropBufferedSramItem: voq sram total bytes error");
    NS_ASSERT_MSG(m_stats.nSramTotalPackets >= 1,
                  "VirtualOutputQueue::DropBufferedSramItem: voq sram total pkts error");
    NS_ASSERT_MSG(m_stats.nSramBufferOccupy >= item->GetPacket()->GetSramBufferOccupy(),
                  "VirtualOutputQueue::DropBufferedSramItem: voq sram buffer occupy error");

    m_stats.nTotalBytes -= item->GetSize();
    m_stats.nTotalPackets -= 1;
    m_stats.nSramTotalBytes -= item->GetSize();
    m_stats.nSramTotalPackets -= 1;
    m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();

    m_stats.nTotalDroppedBytes += item->GetSize();
    m_stats.nTotalDroppedPackets += 1;

    m_tracePacketDropped(GetId());
}

void
VirtualOutputQueue::DropBufferedDramItem(Ptr<QueueDiscItem> item, bool removeDramBuffer)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::DRAM,
                  "VirtualOutputQueue::DropBufferedDramItem: packet location error");
    NS_ASSERT_MSG(m_stats.nTotalBytes >= item->GetSize(),
                  "VirtualOutputQueue::DropBufferedDramItem: voq total bytes error");
    NS_ASSERT_MSG(m_stats.nTotalPackets >= 1,
                  "VirtualOutputQueue::DropBufferedDramItem: voq total pkts error");

    m_stats.nTotalBytes -= item->GetSize();
    m_stats.nTotalPackets -= 1;

    if (removeDramBuffer) {
        NS_ASSERT_MSG(m_stats.nDramBufferOccupy >= 1,
                      "VirtualOutputQueue::DropBufferedDramItem: voq dram buffer occupy error");
        m_stats.nDramBufferOccupy -= 1;
    }

    m_stats.nTotalDroppedBytes += item->GetSize();
    m_stats.nTotalDroppedPackets += 1;

    m_tracePacketDropped(GetId());
}

bool
VirtualOutputQueue::Enqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    bool success = DoEnqueue(item);
    if (success) {
        m_stats.nTotalBytes += item->GetSize();
        m_stats.nTotalPackets += 1;

        if (item->GetPacket()->GetLocation() == Packet::Location::SRAM) {
            m_stats.nSramTotalBytes += item->GetSize();
            m_stats.nSramTotalPackets += 1;
            m_stats.nSramBufferOccupy += item->GetPacket()->GetSramBufferOccupy();
        }

        m_stats.nTotalEnqueuedBytes += item->GetSize();
        m_stats.nTotalEnqueuedPackets += 1;

        m_stats.nTotalArrivalBytes += item->GetSize();
        m_stats.nTotalArrivalPackets += 1;

        m_stats.nPeriodArrivalBytes += item->GetSize();
        m_tracePacketEnqueued(GetId());
    }
    return success;
}

bool
VirtualOutputQueue::Dequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    uint32_t creditBefore = credit;
    uint32_t itemsBefore = items.size();
    Ptr<InternalQueue> queue = GetPrimaryQueue();
    Ptr<const QueueDiscItem> headBefore = nullptr;
    bool queueEmptyBefore = true;
    if (queue)
    {
        queueEmptyBefore = queue->IsEmpty();
        if (!queueEmptyBefore)
        {
            headBefore = queue->Peek();
        }
    }

    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] voq-dequeue-enter"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " voq=" << GetId()
                  << " voq_type=" << GetInstanceTypeId().GetName()
                  << " credit=" << credit
                  << " items_before=" << itemsBefore
                  << " state=" << static_cast<uint32_t>(GetState())
                  << " sram_bytes=" << GetNSramTotalBytes()
                  << " dram_bytes=" << GetNDramTotalBytes()
                  << " total_bytes=" << GetNTotalBytes()
                  << " sram_pkts=" << GetNSramTotalPackets()
                  << " dram_pkts=" << GetNDramTotalPackets()
                  << " total_pkts=" << GetNTotalPackets()
                  << " queue_null=" << (queue == nullptr)
                  << " queue_empty=" << queueEmptyBefore;
        if (headBefore)
        {
            std::cout << " head_uid=" << headBefore->GetPacket()->GetUid()
                      << " head_size=" << headBefore->GetSize()
                      << " head_location="
                      << static_cast<uint32_t>(headBefore->GetPacket()->GetLocation())
                      << " head_bundle=" << headBefore->GetPacket()->GetDramBundleId()
                      << " head_port=" << headBefore->GetPacket()->GetTmDstPort()
                      << " head_tc=" << headBefore->GetPacket()->GetTmTrafficClass()
                      << " head_rank=" << headBefore->GetPacket()->GetRank()
                      << " head_sram_occupy="
                      << headBefore->GetPacket()->GetSramBufferOccupy()
                      << " head_wcache_occupy="
                      << headBefore->GetPacket()->GetWcacheChunckOccupy()
                      << " head_read_complete="
                      << headBefore->GetPacket()->GetTmReadComplete();
        }
        std::cout << std::endl;
    }

    bool success = DoDequeue(credit, items);
    if (HbStallTraceNow())
    {
        Ptr<const QueueDiscItem> headAfter = nullptr;
        bool queueEmptyAfter = true;
        if (queue)
        {
            queueEmptyAfter = queue->IsEmpty();
            if (!queueEmptyAfter)
            {
                headAfter = queue->Peek();
            }
        }

        std::cout << "[HB_STALL] voq-dequeue-do-return"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " voq=" << GetId()
                  << " ok=" << success
                  << " credit_before=" << creditBefore
                  << " credit_after=" << credit
                  << " items_before=" << itemsBefore
                  << " items_after=" << items.size()
                  << " items_added=" << (items.size() - itemsBefore)
                  << " sram_bytes=" << GetNSramTotalBytes()
                  << " dram_bytes=" << GetNDramTotalBytes()
                  << " total_bytes=" << GetNTotalBytes()
                  << " queue_empty=" << queueEmptyAfter;
        if (headAfter)
        {
            std::cout << " head_uid=" << headAfter->GetPacket()->GetUid()
                      << " head_size=" << headAfter->GetSize()
                      << " head_location="
                      << static_cast<uint32_t>(headAfter->GetPacket()->GetLocation())
                      << " head_bundle=" << headAfter->GetPacket()->GetDramBundleId()
                      << " head_port=" << headAfter->GetPacket()->GetTmDstPort()
                      << " head_tc=" << headAfter->GetPacket()->GetTmTrafficClass()
                      << " head_rank=" << headAfter->GetPacket()->GetRank()
                      << " head_sram_occupy="
                      << headAfter->GetPacket()->GetSramBufferOccupy()
                      << " head_wcache_occupy="
                      << headAfter->GetPacket()->GetWcacheChunckOccupy()
                      << " head_read_complete="
                      << headAfter->GetPacket()->GetTmReadComplete();
        }
        std::cout << std::endl;
    }
    if (success) {
        // Themis uses `true + empty items` as a port-block sentinel.
        if (items.empty()) {
            return true;
        }

        bool dequeueDram = false;
        for (auto item : items) {
            NS_ASSERT_MSG(m_stats.nTotalBytes >= item->GetSize(), "VirtualOutputQueue::Dequeue: voq total bytes error");
            NS_ASSERT_MSG(m_stats.nTotalPackets >= 1, "VirtualOutputQueue::Dequeue: voq total pkts error");
            m_stats.nTotalBytes -= item->GetSize();
            m_stats.nTotalPackets -= 1;

            m_stats.nTotalDequeuedBytes += item->GetSize();
            m_stats.nTotalDequeuedPackets += 1;
            m_stats.nPeriodDequeuedBytes += item->GetSize();

            if (item->GetPacket()->GetLocation() == Packet::Location::SRAM) {
                // dequeue from sram
                NS_ASSERT_MSG(!dequeueDram, "VirtualOutputQueue::Dequeue: cannot dequeue from both sram and dram!");
                NS_ASSERT_MSG(m_stats.nSramTotalBytes >= item->GetSize(), "VirtualOutputQueue::Dequeue: voq sram total bytes error");
                NS_ASSERT_MSG(m_stats.nSramTotalPackets >= 1, "VirtualOutputQueue::Dequeue: voq sram total pkts error");
                NS_ASSERT_MSG(m_stats.nSramBufferOccupy >= item->GetPacket()->GetSramBufferOccupy(), "VirtualOutputQueue::Dequeue: voq sram buffer occupy error");
                m_stats.nSramTotalBytes -= item->GetSize();
                m_stats.nSramTotalPackets -= 1;
                m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();
                m_stats.nSramUniqueDequeuedPackets += 1;
            } else {
                // dequeue from dram
                dequeueDram = true;
                m_stats.nDramUniqueDequeuedPackets += 1;
            }
        }

        Ptr<DramBundle> bundle = GetDramBundle();
        uint32_t dequeueBundleId = items[0]->GetPacket()->GetDramBundleId();
        if (dequeueDram && bundle && bundle->GetDramBundleId() == dequeueBundleId) {
            SetDramBundle(nullptr);
        }

        if (dequeueDram) {
            // std::cout << "dequeue bundle: " << dequeueBundleId << std::endl;
            NS_ASSERT_MSG(m_stats.nDramBufferOccupy >= 1, 
                    "VirtualOutputQueue::Dequeue: voq dram buffer occupy error");
            m_stats.nDramBufferOccupy -= 1;
        }

        m_tracePacketDequeued(GetId());
    }

    if (HbStallTraceNow())
    {
        bool queueEmptyAfterStats = true;
        Ptr<const QueueDiscItem> headAfterStats = nullptr;
        if (queue)
        {
            queueEmptyAfterStats = queue->IsEmpty();
            if (!queueEmptyAfterStats)
            {
                headAfterStats = queue->Peek();
            }
        }

        std::cout << "[HB_STALL] voq-dequeue-exit"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " voq=" << GetId()
                  << " ok=" << success
                  << " credit_before=" << creditBefore
                  << " credit_after=" << credit
                  << " items_before=" << itemsBefore
                  << " items_after=" << items.size()
                  << " items_added=" << (items.size() - itemsBefore)
                  << " sram_bytes=" << GetNSramTotalBytes()
                  << " dram_bytes=" << GetNDramTotalBytes()
                  << " total_bytes=" << GetNTotalBytes()
                  << " sram_pkts=" << GetNSramTotalPackets()
                  << " dram_pkts=" << GetNDramTotalPackets()
                  << " total_pkts=" << GetNTotalPackets()
                  << " queue_empty=" << queueEmptyAfterStats;
        if (headAfterStats)
        {
            std::cout << " head_uid=" << headAfterStats->GetPacket()->GetUid()
                      << " head_size=" << headAfterStats->GetSize()
                      << " head_location="
                      << static_cast<uint32_t>(headAfterStats->GetPacket()->GetLocation())
                      << " head_bundle=" << headAfterStats->GetPacket()->GetDramBundleId()
                      << " head_port=" << headAfterStats->GetPacket()->GetTmDstPort()
                      << " head_tc=" << headAfterStats->GetPacket()->GetTmTrafficClass()
                      << " head_rank=" << headAfterStats->GetPacket()->GetRank()
                      << " head_sram_occupy="
                      << headAfterStats->GetPacket()->GetSramBufferOccupy()
                      << " head_wcache_occupy="
                      << headAfterStats->GetPacket()->GetWcacheChunckOccupy()
                      << " head_read_complete="
                      << headAfterStats->GetPacket()->GetTmReadComplete();
        }
        std::cout << std::endl;
    }

    return success;
}

bool
VirtualOutputQueue::Evict(uint32_t chunckSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);
    bool success = DoEvict(chunckSize, maxChunckNum, items);
    
    if (success) {
        for (auto item : items) {
            NS_ASSERT_MSG(
                item->GetPacket()->GetLocation() == Packet::Location::SRAM, 
                "VirtualOutputQueue::Evict: packet location error"
            );

            // dequeue from sram voq and enqueue to dram
            NS_ASSERT_MSG(m_stats.nSramTotalBytes >= item->GetSize(), 
                "VirtualOutputQueue::Evict: voq sram total bytes error");
            NS_ASSERT_MSG(m_stats.nSramTotalBytes >= 1, 
                "VirtualOutputQueue::Evict: voq sram total pkts error");
            NS_ASSERT_MSG(m_stats.nSramBufferOccupy >= item->GetPacket()->GetSramBufferOccupy(), 
                "VirtualOutputQueue::Evict: voq sram buffer occupy error");
                
            m_stats.nSramTotalBytes -= item->GetSize();
            m_stats.nSramTotalPackets -= 1;
            m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();
        }

        m_stats.nDramBufferOccupy += 1;

        m_tracePacketEvicted(GetId());
    }

    return success;
}

void
VirtualOutputQueue::MoveItemToDram(Ptr<QueueDiscItem> item, bool newDramBuffer)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::SRAM,
                  "VirtualOutputQueue::MoveItemToDram: packet location error");
    NS_ASSERT_MSG(m_stats.nSramTotalBytes >= item->GetSize(),
                  "VirtualOutputQueue::MoveItemToDram: voq sram total bytes error");
    NS_ASSERT_MSG(m_stats.nSramTotalPackets >= 1,
                  "VirtualOutputQueue::MoveItemToDram: voq sram total pkts error");
    NS_ASSERT_MSG(m_stats.nSramBufferOccupy >= item->GetPacket()->GetSramBufferOccupy(),
                  "VirtualOutputQueue::MoveItemToDram: voq sram buffer occupy error");

    m_stats.nSramTotalBytes -= item->GetSize();
    m_stats.nSramTotalPackets -= 1;
    m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();

    if (newDramBuffer) {
        m_stats.nDramBufferOccupy += 1;
        m_tracePacketEvicted(GetId());
    }
}

void
VirtualOutputQueue::MoveItemToSram(Ptr<QueueDiscItem> item, bool removeDramBuffer)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::DRAM,
                  "VirtualOutputQueue::MoveItemToSram: packet location error");

    m_stats.nSramTotalBytes += item->GetSize();
    m_stats.nSramTotalPackets += 1;
    m_stats.nSramBufferOccupy += item->GetPacket()->GetSramBufferOccupy();

    if (removeDramBuffer) {
        NS_ASSERT_MSG(m_stats.nDramBufferOccupy >= 1,
                      "VirtualOutputQueue::MoveItemToSram: voq dram buffer occupy error");
        m_stats.nDramBufferOccupy -= 1;
    }
}

void
VirtualOutputQueue::AttachDramBundle(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(bundle, "VirtualOutputQueue::AttachDramBundle: dram bundle should not be null");

    if (m_lastDramBundle != bundle) {
        // std::cout << "alloc bundle: " << bundle->GetDramBundleId() << std::endl;
        m_stats.nDramBufferOccupy += 1;
        m_lastDramBundle = bundle;
    }
}

void
VirtualOutputQueue::ClearNPeriodDequeuedBytes()
{
    NS_LOG_FUNCTION(this);
    m_stats.nPeriodDequeuedBytes = 0;
}

void
VirtualOutputQueue::ClearNPeriodArrivalBytes()
{
    NS_LOG_FUNCTION(this);
    m_stats.nPeriodArrivalBytes = 0;
}

void
VirtualOutputQueue::UpdateAgerageTotalBytes()
{
    NS_LOG_FUNCTION(this);
    uint64_t oldAvgQlen = m_stats.nAverageTotalBytes;
    uint64_t qlen = m_stats.nTotalBytes;
    double factor = GetAverageFactor();
    m_stats.nAverageTotalBytes = (1 - factor) * (double)oldAvgQlen + factor * (double)qlen;
}

void
VirtualOutputQueue::SetLastRank(uint64_t rank)
{
    NS_LOG_FUNCTION(this);
    m_stats.lastRank = rank;
}

uint64_t
VirtualOutputQueue::GetLastRank() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.lastRank;
}

void
VirtualOutputQueue::SetStep(uint32_t step)
{
    NS_LOG_FUNCTION(this);
    m_stats.step = step;
}

uint32_t
VirtualOutputQueue::GetStep() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.step;
}

void
VirtualOutputQueue::SetDramBundle(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    m_lastDramBundle = bundle;
}

Ptr<DramBundle>
VirtualOutputQueue::GetDramBundle() const
{
    NS_LOG_FUNCTION(this);
    return m_lastDramBundle;
}

} // namespace ns3
