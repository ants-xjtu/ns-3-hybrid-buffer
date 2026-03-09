#include "hybrid-virtual-output-queue.h"
#include "ns3/packet.h"
#include "virtual-output-queue.h"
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
    if (item->GetPacket()->GetLocation() != Packet::Location::SRAM) {
        NS_LOG_ERROR("HybridVirtualOutputQueue::DoEnqueue: location error");
        return false;
    }
    return GetPrimaryQueue()->Enqueue(item);
}

bool
HybridVirtualOutputQueue::DoDequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued)
{
    NS_LOG_FUNCTION(this);

    Stats stats = GetStats();
    if (GetState() == State::STABLE && stats.GetNDramTotalBytes() == 0) {
        // std::cout << stats.GetNDramTotalBytes() << std::endl;
        // dequeue from sram voq
        Ptr<Queue<QueueDiscItem>> sram_voq = GetPrimaryQueue();
        NS_ASSERT_MSG(sram_voq, "HybridVirtualOutputQueue::DoDequeue: can not get sram voq");

        Ptr<const QueueDiscItem> item = sram_voq->Peek();
        // check if voq is empty
        if (item == nullptr) {
            // note: we need return true here
            // so that upper level scheduler will skip empty queue
            return true;
        }

        if (item->GetSize() > credit) {
            // can not dequeue
            return false;
        }
        // std::cout << "packet dequeued from sram: " << item->GetPacket()->GetUid() << ", " << item->GetPacket()->GetRank() << std::endl;
        // dequeue one packet
        credit -= item->GetSize();
        packetDequeued.emplace_back(sram_voq->Dequeue());
    } else {
        // dequeue from dram voq
        Ptr<Queue<QueueDiscItem>> dram_voq = GetSecondaryQueue();
        NS_ASSERT_MSG(dram_voq, "HybridVirtualOutputQueue::DoDequeue: can not get dram voq");

        Ptr<const QueueDiscItem> item = dram_voq->Peek();
        // check if voq is empty
        if (item == nullptr) {
            return true;
        }

        Ptr<Packet> packet = item->GetPacket();
        NS_ASSERT_MSG(
            (packet->GetLocation() == Packet::Location::WBUFFER) || (packet->GetLocation() == Packet::Location::DRAM), 
            "HybridVirtualOutputQueue::DoDequeue: packet should be in wcache or dram"
        );
        // if (packet->GetLocation() != Packet::DRAM) {
        //     return false;
        // }

        int buffer_id = packet->GetDramBufferId();
        if (packet->GetPackedPacketSize() > credit) {
            // std::cout << "credit: " << credit << " is not enough: " << packet->GetPackedPacketSize() << std::endl;
            return false;
        }
        credit -= packet->GetPackedPacketSize();
        // dequeue batch packets
        while (item && (buffer_id == item->GetPacket()->GetDramBufferId())) {
            // std::cout << "packet dequeued from dram: " << item->GetPacket()->GetUid() << std::endl;
            packetDequeued.emplace_back(dram_voq->Dequeue());
            item = dram_voq->Peek();
        }
    }

    return true;
}

bool
HybridVirtualOutputQueue::DoEvict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);

    // if (GetState() != CONGEST) {
    //     // only do evict in congest state
    //     return false;
    // }

    Ptr<Queue<QueueDiscItem>> sram_voq = GetPrimaryQueue();
    NS_ASSERT_MSG(sram_voq, "HybridVirtualOutputQueue::DoEvict: can not get sram voq");

    Ptr<Queue<QueueDiscItem>> dram_voq = GetSecondaryQueue();
    NS_ASSERT_MSG(dram_voq, "HybridVirtualOutputQueue::DoDequeue: can not get dram voq");

    uint32_t current_pkts = sram_voq->GetNPackets();   
    uint32_t current_bytes = sram_voq->GetNBytes();

    // can not fill up one batch
    if (current_bytes < maxBytes && current_pkts < maxPackets) {
        // std::cout << "can not fill up one batch" << std::endl;
        return false;
    }
    
    uint64_t batch_packets = 0;
    uint64_t batch_bytes = 0;
    // evict from sram voq
    Ptr<const QueueDiscItem> item = sram_voq->Peek();
    while (item && ((batch_packets < maxPackets) && (batch_bytes + item->GetSize() <= maxBytes))) {
        // enqueue it to dram voq
        Ptr<QueueDiscItem> deque_item = sram_voq->Dequeue();
        // std::cout << "packet evict: " << deque_item->GetPacket()->GetUid() << ", " << deque_item->GetPacket()->GetRank() << std::endl;
        batch_bytes += deque_item->GetSize();
        batch_packets += 1;

        dram_voq->Enqueue(deque_item);
        packetEvicted.emplace_back(deque_item);
        item = sram_voq->Peek();
    }

    for (auto& item : packetEvicted) {
        // set packed packet size for each evict packet
        item->GetPacket()->SetPackedPacketSize(batch_bytes);
    }

    NS_ASSERT_MSG(!packetEvicted.empty(), "HybridVirtualOutputQueue::DoEvict: can not evict empty batch");

    return true;
}

bool
HybridVirtualOutputQueue::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    if (GetPrimaryQueue() == nullptr) {
        SetPrimaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    if (GetSecondaryQueue() == nullptr) {
        SetSecondaryQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    return true;
}

uint64_t
HybridVirtualOutputQueue::GetEvictBatchSize()
{
    NS_LOG_FUNCTION(this);
    
    if (GetState() == State::CONGEST) {
        return GetStats().GetNSramTotalBytes();
    }

    return 0;
}

} // namespace ns3