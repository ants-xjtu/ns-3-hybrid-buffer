#include "virtual-output-queue.h"
#include "ns3/packet.h"
#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("VirtualOutputQueue");

NS_OBJECT_ENSURE_REGISTERED(VirtualOutputQueue);

VirtualOutputQueue::Stats::Stats()
    : nSramTotalBytes(0),
    nTotalBytes(0),
    nSramBufferOccupy(0),
    nDramBufferOccupy(0),
    nTotalDroppedPackets(0),
    nTotalDroppedBytes(0)
{
    NS_LOG_FUNCTION(this);
}

uint64_t
VirtualOutputQueue::Stats::GetNSramTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return nSramTotalBytes;
}

uint64_t
VirtualOutputQueue::Stats::GetNTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalBytes;
}

uint64_t
VirtualOutputQueue::Stats::GetNDramTotalBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalBytes - nSramTotalBytes;
}

uint64_t
VirtualOutputQueue::Stats::GetNSramBufferOccupy() const
{
    NS_LOG_FUNCTION(this);
    return nSramBufferOccupy;
}

uint64_t
VirtualOutputQueue::Stats::GetNDramBufferOccupy() const
{
    NS_LOG_FUNCTION(this);
    return nDramBufferOccupy;
}

uint64_t
VirtualOutputQueue::Stats::GetNTotalDroppedBytes() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDroppedBytes;
}

uint64_t
VirtualOutputQueue::Stats::GetNTotalDroppedPackets() const
{
    NS_LOG_FUNCTION(this);
    return nTotalDroppedPackets;
}

TypeId 
VirtualOutputQueue::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::VirtualOutputQueue")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddAttribute("MaxSize",
                          "The max queue size",
                          QueueSizeValue(QueueSize("16MB")),
                          MakeQueueSizeAccessor(&VirtualOutputQueue::SetMaxSize, &VirtualOutputQueue::GetMaxSize),
                          MakeQueueSizeChecker())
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
    : m_state(State::STABLE)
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
    m_tracePacketDropped(item);
}

bool
VirtualOutputQueue::Enqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    bool success = DoEnqueue(item);
    if (success) {
        m_stats.nTotalBytes += item->GetSize();
        m_stats.nSramTotalBytes += item->GetSize();
        m_stats.nSramBufferOccupy += item->GetPacket()->GetSramBufferOccupy();
        m_tracePacketEnqueued(item);
    }
    return success;
}

bool
VirtualOutputQueue::Dequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued)
{
    NS_LOG_FUNCTION(this);
    bool success = DoDequeue(credit, packetDequeued);
    if (success) {
        bool dequeue_dram = false;
        for (auto &item : packetDequeued) {
            m_stats.nTotalBytes -= item->GetSize();
            if (item->GetPacket()->GetLocation() == Packet::Location::ONCHIPBUFFER) {
                // dequeue from sram
                m_stats.nSramTotalBytes -= item->GetSize();
                m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();
            } else if (item->GetPacket()->GetLocation() == Packet::Location::OFFCHIPBUFFER) {
                dequeue_dram = true;
            }
            m_tracePacketDequeued(item);
        }
        if (dequeue_dram) {
            // dequeue packed packets
            m_stats.nDramBufferOccupy -= 1;
        }
    }

    return success;
}

bool
VirtualOutputQueue::Evict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);
    bool success =  DoEvict(maxPackets, maxBytes, packetEvicted);
    if (success) {
        // packed packets into one dram buffer
        m_stats.nDramBufferOccupy += 1;
        for (auto &item : packetEvicted) {
            // dequeue from sram voq and enqueue to dram
            m_stats.nSramTotalBytes -= item->GetSize();
            m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();
            m_tracePacketEvicted(item);
        }
    }

    return success;
}

void
VirtualOutputQueue::SetMaxSize(QueueSize size)
{
    NS_LOG_FUNCTION(this);
    m_maxSize = size;
}

QueueSize
VirtualOutputQueue::GetMaxSize() const
{
    NS_LOG_FUNCTION(this);
    return m_maxSize;
}

} // namespace ns3