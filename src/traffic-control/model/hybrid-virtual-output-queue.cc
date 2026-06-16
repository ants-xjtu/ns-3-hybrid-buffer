#include "hybrid-virtual-output-queue.h"

#include "ns3/packet.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/object-factory.h"
#include "ns3/simulator.h"

#include <cstdlib>
#include <cstdint>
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

const char*
HbVoqStateName(ns3::VirtualOutputQueue::State state)
{
    switch (state)
    {
    case ns3::VirtualOutputQueue::State::STABLE:
        return "stable";
    case ns3::VirtualOutputQueue::State::CONGEST:
        return "congest";
    }
    return "unknown";
}

} // namespace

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

    const uint32_t creditBefore = credit;
    const auto state = GetState();
    Ptr<InternalQueue> primary = GetPrimaryQueue();
    Ptr<InternalQueue> secondary = GetSecondaryQueue();
    const bool primaryEmpty = (primary == nullptr) || primary->IsEmpty();
    const bool secondaryEmpty = (secondary == nullptr) || secondary->IsEmpty();

    auto logResult = [&](const char* reason, bool ok, uint32_t itemsBefore) {
        if (!HbStallTraceNow())
        {
            return;
        }

        std::cout << "[HB_STALL] hybrid-voq-dequeue"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " voq=" << GetId()
                  << " state=" << HbVoqStateName(state)
                  << " reason=" << reason
                  << " ok=" << ok
                  << " items_added=" << (items.size() - itemsBefore)
                  << " credit_before=" << creditBefore
                  << " credit_after=" << credit
                  << " sram_bytes=" << GetNSramTotalBytes()
                  << " sram_pkts=" << GetNSramTotalPackets()
                  << " dram_bytes=" << GetNDramTotalBytes()
                  << " dram_pkts=" << GetNDramTotalPackets()
                  << " total_bytes=" << GetNTotalBytes()
                  << " total_pkts=" << GetNTotalPackets()
                  << " primary_empty=" << primaryEmpty
                  << " secondary_empty=" << secondaryEmpty;
        if (primary && !primary->IsEmpty())
        {
            Ptr<const QueueDiscItem> head = primary->Peek();
            std::cout << " primary_head_uid=" << head->GetPacket()->GetUid()
                      << " primary_head_size=" << head->GetSize();
        }
        if (secondary && !secondary->IsEmpty())
        {
            Ptr<const QueueDiscItem> head = secondary->Peek();
            std::cout << " secondary_head_uid=" << head->GetPacket()->GetUid()
                      << " secondary_head_size=" << head->GetSize()
                      << " secondary_head_bundle=" << head->GetPacket()->GetDramBundleId();
        }
        std::cout << std::endl;
    };

    Ptr<InternalQueue> queue;
    const uint32_t itemsBefore = items.size();
    const uint64_t dramBytes = GetNDramTotalBytes();
    if (dramBytes == 0) {
        queue = primary;
        NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get sram queue");
        
        if (queue->IsEmpty()) {
            logResult(state == State::CONGEST ? "congest_dram0_primary_empty" :
                                                "stable_dram0_primary_empty",
                      false,
                      itemsBefore);
            return false;
        }

        Ptr<const QueueDiscItem> head = queue->Peek();
        if (head && head->GetSize() > credit) {
            logResult(state == State::CONGEST ?
                          "congest_dram0_credit_too_small_for_primary_head" :
                          "stable_dram0_credit_too_small_for_primary_head",
                      false,
                      itemsBefore);
            return false;
        }

        // dequeue batch packets
        while (head && head->GetSize() <= credit) {
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }

        bool ok = !items.empty();
        logResult(ok ? (state == State::CONGEST ? "congest_dram0_primary_dequeued" :
                                                   "stable_dram0_primary_dequeued") :
                       (state == State::CONGEST ? "congest_dram0_primary_no_items" :
                                                   "stable_dram0_primary_no_items"),
                  ok,
                  itemsBefore);
        return ok;
    } else {
        queue = secondary;
        NS_ASSERT_MSG(queue, "HybridVirtualOutputQueue::DoDequeue: can not get dram queue");

        if (queue->IsEmpty()) {
            if (dramBytes > 0) {
                logResult("dram_bytes_nonzero_secondary_empty", false, itemsBefore);
            } else if (state == State::CONGEST) {
                logResult("congest_secondary_empty", false, itemsBefore);
            } else {
                logResult("dram_branch_secondary_empty", false, itemsBefore);
            }
            return false;
        }

        Ptr<const QueueDiscItem> head = queue->Peek();
        if (head && head->GetSize() > credit) {
            logResult("dram_branch_credit_too_small_for_secondary_head", false, itemsBefore);
            return false;
        }

        uint32_t dramBundleId = head->GetPacket()->GetDramBundleId();
        // dequeue batch packets
        while (head && head->GetPacket()->GetDramBundleId() == dramBundleId) {
            NS_ASSERT_MSG(credit >= head->GetSize(), "HybridVirtualOutputQueue::DoDequeue: credit overflow");
            credit -= head->GetSize();
            items.emplace_back(queue->Dequeue());
            head = queue->Peek();
        }

        bool ok = !items.empty();
        logResult(ok ? "dram_branch_bundle_dequeued" : "dram_branch_no_items", ok, itemsBefore);
        return ok;
    }

    logResult("unreachable", false, itemsBefore);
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