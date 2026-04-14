#include "hybrid-virtual-output-queue.h"

#include "ns3/packet.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/object-factory.h"

#include <cstdint>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("HybridVirtualOutputQueue");

NS_OBJECT_ENSURE_REGISTERED(HybridVirtualOutputQueue);

TypeId 
HybridVirtualOutputQueue::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::HybridVirtualOutputQueue")
            .SetParent<VirtualOutputQueue>()
            .SetGroupName("TrafficControl")
            .AddConstructor<HybridVirtualOutputQueue>()
        ;

    return tid;
}

void
HybridVirtualOutputQueue::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_secondaryQueue = nullptr;
    VirtualOutputQueue::DoDispose();
}

HybridVirtualOutputQueue::HybridVirtualOutputQueue()
    : VirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

HybridVirtualOutputQueue::~HybridVirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

void
HybridVirtualOutputQueue::SetSecondaryQueue(Ptr<InternalQueue> queue)
{
    NS_LOG_FUNCTION(this);
    m_secondaryQueue = queue;
}

Ptr<HybridVirtualOutputQueue::InternalQueue>
HybridVirtualOutputQueue::GetSecondaryQueue() const
{
    NS_LOG_FUNCTION(this);
    return m_secondaryQueue;
}

bool
HybridVirtualOutputQueue::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::SRAM, 
        "HybridVirtualOutputQueue::DoEnqueue: only enqueue sram packets");
    Ptr<InternalQueue> queue = GetPrimaryQueue();
    NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get sram queue");
    return queue->Enqueue(item);
}

bool
HybridVirtualOutputQueue::DoDequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> queue;
    if (GetState() == State::STABLE && GetNDramTotalBytes() == 0) {
        queue = GetPrimaryQueue();
        NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get sram queue");
        
        if (queue->IsEmpty()) {
            // std::cout << "sram voq: " << GetId() << " is empty" << std::endl;
            return false;
        }

        Ptr<const QueueDiscItem> head = queue->Peek();
        // dequeue batch packets
        while (head && head->GetSize() <= credit) {
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }

        return !items.empty();
    } else {
        queue = GetSecondaryQueue();
        NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get sram queue");

        if (queue->IsEmpty()) {
            // std::cout << "dram voq: " << GetId() << " is empty" << std::endl;
            return false;
        }

        Ptr<const QueueDiscItem> head = queue->Peek();
        uint32_t dramBundleId = head->GetPacket()->GetDramBundleId();
        // dequeue batch packets
        // std::cout << "dequeue bundle: " << dramBundleId << std::endl;
        while (head && head->GetPacket()->GetDramBundleId() == dramBundleId) {
            // std::cout << head->GetPacket()->GetDramBundleId() << ", " << dramBundleId << std::endl;
            // std::cout << "size: " << head->GetSize() << ", credit: " << credit << ", id: " << head->GetPacket()->GetUid() << std::endl;
            NS_ASSERT_MSG(credit >= head->GetSize(), "HybridVirtualOutputQueue::DoDequeue: credit overflow");
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }

        return !items.empty();
    }

    return false;
}

bool
HybridVirtualOutputQueue::DoEvict(uint32_t chunckSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> sramQueue = GetPrimaryQueue();
    NS_ASSERT_MSG(sramQueue, "HybridVirtualOutputQueue::DoEvict: can not get sram queue");

    Ptr<InternalQueue> dramQueue = GetSecondaryQueue();
    NS_ASSERT_MSG(dramQueue, "HybridVirtualOutputQueue::DoEvict: can not get dram queue");

    Ptr<const QueueDiscItem> head = sramQueue->Peek();

    if (GetState() == State::STABLE || GetSramOnlyFlag()) {
        return false;
    }

    if (sramQueue->IsEmpty()) {
        return false;
    }

    uint32_t size = head->GetSize();
    uint32_t chunckOccupy = (size + chunckSize - 1) / chunckSize;
    uint32_t totalChunck = 0;
    // std::cout << "make evict bundle" << std::endl;
    while (head && chunckOccupy + totalChunck <= maxChunckNum) {
        // std::cout << "evict: " << chunckOccupy << ", size: " << size << ", id: " << head->GetPacket()->GetUid() << std::endl;
        head->GetPacket()->SetWcacheChunckOccupy(chunckOccupy);
        totalChunck += chunckOccupy;
        items.emplace_back(sramQueue->Dequeue());
        head = sramQueue->Peek();
        if (head) {
            size = head->GetSize();
            chunckOccupy = (size + chunckSize - 1) / chunckSize;
        }
    }

    for (auto &item : items) {
        dramQueue->Enqueue(item);
    }

    return !items.empty();
}

bool
HybridVirtualOutputQueue::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    if (GetPrimaryQueue() == nullptr) {
        SetPrimaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
                "MaxSize", QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_maxQueueSize))));
    }

    if (GetSecondaryQueue() == nullptr) {
        SetSecondaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
                "MaxSize", QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_maxQueueSize))));
    }

    return true;
}

} // namespace ns3