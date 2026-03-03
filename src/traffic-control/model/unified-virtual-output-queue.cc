#include "unified-virtual-output-queue.h"
#include "ns3/packet.h"
#include "traffic-manager.h"
#include "virtual-output-queue.h"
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
    
    Ptr<InternalQueue> voq = GetPrimaryQueue();
    NS_ASSERT_MSG(voq, "UnifiedVirtualOutputQueue::DoEnqueue: primary queue not set");

    Ptr<InternalQueue> evict_queue = GetEvictQueue();
    NS_ASSERT_MSG(evict_queue, "UnifiedVirtualOutputQueue::DoEnqueue: evict queue not set");

    if (item->GetPacket()->GetLocation() == Packet::Location::SRAM) {
        return voq->Enqueue(item);
    } 
    
    if (item->GetPacket()->GetLocation() == Packet::Location::EVICT) {
        // both enqueue voq and evict queue
        bool ok = voq->Enqueue(item);
        if (!ok) {
            return false;
        }

        ok = evict_queue->Enqueue(item);
        NS_ASSERT_MSG(ok, "UnifiedVirtualOutputQueue::DoEnqueue: evict enqueue failed");
        return true;
    }

    // default drop
    return false;
}

bool
UnifiedVirtualOutputQueue::DoDequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued)
{
    NS_LOG_FUNCTION(this);

    Ptr<Queue<QueueDiscItem>> voq = GetPrimaryQueue();
    NS_ASSERT_MSG(voq, "HybridVirtualOutputQueue::DoDequeue: can not get voq");

    Ptr<Queue<QueueDiscItem>> evict_queue = GetEvictQueue();
    NS_ASSERT_MSG(evict_queue, "HybridVirtualOutputQueue::DoDequeue: can not get evict queue");

    Ptr<const QueueDiscItem> item = voq->Peek();

    if (item == nullptr) {
        // note: we need return true here
        // so that upper level scheduler will skip empty queue
        return true;
    }

    if (item->GetPacket()->GetLocation() == Packet::SRAM) {
        // dequeue from sram
        // check if voq is empty
        if (item->GetSize() > credit) {
            // can not dequeue
            return false;
        }

        // std::cout << "packet dequeued from sram" << std::endl;
        // dequeue one packet
        credit -= item->GetSize();
        packetDequeued.emplace_back(voq->Dequeue());
    } else {
        // dequeue from dram
        int buffer_id = item->GetPacket()->GetDramBufferId();
        uint64_t dramPacketSize = item->GetPacket()->GetPackedPacketSize();
        if (dramPacketSize > credit) {
            // std::cout << "credit: " << credit << " is not enough: " << packet->GetPackedPacketSize() << std::endl;
            return false;
        }

        std::cout << "dram location: " << item->GetPacket()->GetLocation() << std::endl;
        std::cout << "packed size: " << dramPacketSize << std::endl;
        credit -= dramPacketSize;
        // dequeue batch packets
        while (item && (buffer_id == item->GetPacket()->GetDramBufferId())) {
            // check read from evict queue
            Packet::Location location = item->GetPacket()->GetLocation();
            NS_ASSERT_MSG(
                (location == Packet::Location::DRAM) || (location == Packet::Location::WBUFFER) || (location == Packet::Location::EVICT), 
                "SwitchMmu::PacketDequeued: dram dequeue location error"
            );
            
            // pop items from evict queue
            if (item->GetPacket()->GetLocation() == Packet::Location::EVICT) {
                std::cout << "packet dequeued from evict queue" << std::endl;
                Ptr<const QueueDiscItem> evictItem = evict_queue->Peek();
                NS_ASSERT_MSG(evictItem, "UnifiedVirtualOutputQueue::DoDequeue: evict packet should be in evict queue");
                NS_ASSERT_MSG(
                    evictItem->GetPacket()->GetUid() == item->GetPacket()->GetUid(), 
                    "UnifiedVirtualOutputQueue::DoDequeue: evict packet should have same uid"
                );
                evict_queue->Dequeue();
            }

            
            packetDequeued.emplace_back(voq->Dequeue());
            item = voq->Peek();

            if (item == nullptr) {
                std::cout << "no more packets" << std::endl;
            }
            std::cout << "packet dequeued from dram: " << item->GetPacket()->GetDramBufferId() << ", " << buffer_id << ", " << item->GetPacket()->GetUid() << ", " << item->GetPacket()->GetLocation() << std::endl;
        }
    }

    return true;
}

bool
UnifiedVirtualOutputQueue::DoEvict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);

    Ptr<Queue<QueueDiscItem>> voq = GetPrimaryQueue();
    NS_ASSERT_MSG(voq, "HybridVirtualOutputQueue::DoEvict: can not get voq");

    Ptr<Queue<QueueDiscItem>> evict_queue = GetEvictQueue();
    NS_ASSERT_MSG(evict_queue, "HybridVirtualOutputQueue::DoEvict: can not get evict queue");

    uint32_t current_pkts = evict_queue->GetNPackets();   
    uint32_t current_bytes = evict_queue->GetNBytes();

    // can not fill up one batch
    if (current_bytes < maxBytes && current_pkts < maxPackets) {
        return false;
    }
    
    uint64_t batch_packets = 0;
    uint64_t batch_bytes = 0;
    // evict from evict queue
    Ptr<const QueueDiscItem> item = evict_queue->Peek();
    while (item && batch_packets < maxPackets && batch_bytes + item->GetSize() <= maxBytes) {
        // enqueue it to dram voq
        Ptr<QueueDiscItem> deque_item = evict_queue->Dequeue();
        
        batch_bytes += deque_item->GetSize();
        batch_packets += 1;

        packetEvicted.emplace_back(deque_item);
        item = evict_queue->Peek();
    }

    for (auto& item : packetEvicted) {
        // set packed packet size for each evict packet
        std::cout << "evict packet: " << item->GetPacket()->GetUid() << std::endl;
        item->GetPacket()->SetPackedPacketSize(batch_bytes);
    }

    NS_ASSERT_MSG(!packetEvicted.empty(), "HybridVirtualOutputQueue::DoEvict: can not evict empty batch");

    return true;
}

bool
UnifiedVirtualOutputQueue::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    if (GetPrimaryQueue() == nullptr) {
        SetPrimaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    if (GetEvictQueue() == nullptr) {
        SetEvictQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    return true;
}

uint64_t 
UnifiedVirtualOutputQueue::GetEvictBatchSize()
{
    NS_LOG_FUNCTION(this);
    return GetEvictQueue()->GetNBytes();
}

} // namespace ns3