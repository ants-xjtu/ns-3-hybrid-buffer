#include "unified-virtual-output-queue.h"

#include "ns3/packet.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/object-factory.h"

#include <cstdint>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("UnifiedVirtualOutputQueue");

NS_OBJECT_ENSURE_REGISTERED(UnifiedVirtualOutputQueue);

TypeId 
UnifiedVirtualOutputQueue::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::UnifiedVirtualOutputQueue")
            .SetParent<VirtualOutputQueue>()
            .SetGroupName("TrafficControl")
            .AddConstructor<UnifiedVirtualOutputQueue>()
        ;

    return tid;
}

void
UnifiedVirtualOutputQueue::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_evictQueue = nullptr;
    VirtualOutputQueue::DoDispose();
}

UnifiedVirtualOutputQueue::UnifiedVirtualOutputQueue()
    : VirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

UnifiedVirtualOutputQueue::~UnifiedVirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

void
UnifiedVirtualOutputQueue::SetEvictQueue(Ptr<InternalQueue> queue)
{
    NS_LOG_FUNCTION(this);
    m_evictQueue = queue;
}

Ptr<UnifiedVirtualOutputQueue::InternalQueue>
UnifiedVirtualOutputQueue::GetEvictQueue() const
{
    NS_LOG_FUNCTION(this);
    return m_evictQueue;
}

bool
UnifiedVirtualOutputQueue::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(item->GetPacket()->GetLocation() != Packet::Location::NOTINBUFFER, 
        "UnifiedVirtualOutputQueue::DoEnqueue: packet should be buffered in sram or dram"
    );
    Ptr<InternalQueue> queue = GetPrimaryQueue();
    NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoEnqueue: can not get voq");
    return queue->Enqueue(item);
}

bool
UnifiedVirtualOutputQueue::DoDequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> queue = GetPrimaryQueue();
    NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get voq");

    if (queue->IsEmpty()) {
        return false;
    }

    Ptr<const QueueDiscItem> head = queue->Peek();

    if (head == nullptr) {
        return false;
    }

    uint32_t dramBundleId = head->GetPacket()->GetDramBundleId();
    if (head->GetPacket()->GetLocation() == Packet::Location::SRAM) {
        while (head 
            && head->GetPacket()->GetLocation() == Packet::Location::SRAM
            && head->GetSize() <= credit) {
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }
    } else if (head->GetPacket()->GetLocation() == Packet::Location::DRAM) {
        while (head 
            && head->GetPacket()->GetLocation() == Packet::Location::DRAM
            && head->GetPacket()->GetDramBundleId() == dramBundleId
            && head->GetSize() <= credit) {
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }
    } else {
        NS_ASSERT_MSG(false, "UnifiedVirtualOutputQueue::DoDequeue: location error");
    }

    return !items.empty();
}

bool
UnifiedVirtualOutputQueue::DoEvict(uint32_t chunckSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);
    
    Ptr<InternalQueue> queue = GetEvictQueue();
    NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoEvict: can not get evict queue");
    
    if (queue->IsEmpty()) {
        return false;
    }

    return true;
}

bool
UnifiedVirtualOutputQueue::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    if (GetPrimaryQueue() == nullptr) {
        SetPrimaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
                "MaxSize", QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_maxQueueSize))));
    }

    if (GetEvictQueue() == nullptr) {
        SetEvictQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
                "MaxSize", QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_maxQueueSize))));
    }

    return true;
}

} // namespace ns3