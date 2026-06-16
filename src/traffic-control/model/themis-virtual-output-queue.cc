#include "themis-virtual-output-queue.h"

#include "themis-fifo-queue.h"

#include "ns3/fatal-error.h"
#include "ns3/log.h"
#include "ns3/object-factory.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"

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

NS_LOG_COMPONENT_DEFINE("ThemisVirtualOutputQueue");

NS_OBJECT_ENSURE_REGISTERED(ThemisVirtualOutputQueue);

TypeId
ThemisVirtualOutputQueue::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::ThemisVirtualOutputQueue")
            .SetParent<VirtualOutputQueue>()
            .SetGroupName("TrafficControl")
            .AddConstructor<ThemisVirtualOutputQueue>();
    return tid;
}

ThemisVirtualOutputQueue::ThemisVirtualOutputQueue()
    : VirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

ThemisVirtualOutputQueue::~ThemisVirtualOutputQueue()
{
    NS_LOG_FUNCTION(this);
}

void
ThemisVirtualOutputQueue::SetHeadBundleReadRequestCallback(HeadBundleReadRequestCallback cb)
{
    NS_LOG_FUNCTION(this);
    m_headBundleReadRequest = cb;
}

void
ThemisVirtualOutputQueue::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_headBundleReadRequest = HeadBundleReadRequestCallback();
    VirtualOutputQueue::DoDispose();
}

bool
ThemisVirtualOutputQueue::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(item->GetPacket()->GetLocation() != Packet::Location::NOTINBUFFER,
                  "ThemisVirtualOutputQueue::DoEnqueue: packet should be buffered in sram or dram");
    Ptr<InternalQueue> queue = GetPrimaryQueue();
    NS_ASSERT_MSG(queue, "ThemisVirtualOutputQueue::DoEnqueue: can not get voq");
    return queue->Enqueue(item);
}

bool
ThemisVirtualOutputQueue::DoDequeue(uint32_t& credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> queue = GetPrimaryQueue();
    NS_ASSERT_MSG(queue, "ThemisVirtualOutputQueue::DoDequeue: can not get voq");

    auto logResult = [&](const char* reason, bool ok, Ptr<const QueueDiscItem> head) {
        if (!HbStallTraceNow())
        {
            return;
        }

        std::cout << "[HB_STALL] themis-voq-dequeue"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " voq=" << GetId()
                  << " reason=" << reason
                  << " ok=" << ok
                  << " credit=" << credit
                  << " sram_bytes=" << GetNSramTotalBytes()
                  << " dram_bytes=" << GetNDramTotalBytes()
                  << " total_bytes=" << GetNTotalBytes()
                  << " queue_empty=" << queue->IsEmpty();
        if (head)
        {
            std::cout << " head_uid=" << head->GetPacket()->GetUid()
                      << " head_size=" << head->GetSize()
                      << " head_location=" << static_cast<uint32_t>(head->GetPacket()->GetLocation())
                      << " head_bundle=" << head->GetPacket()->GetDramBundleId()
                      << " head_port=" << head->GetPacket()->GetTmDstPort()
                      << " head_tc=" << head->GetPacket()->GetTmTrafficClass()
                      << " head_rank=" << head->GetPacket()->GetRank()
                      << " head_sram_occupy=" << head->GetPacket()->GetSramBufferOccupy()
                      << " head_wcache_occupy=" << head->GetPacket()->GetWcacheChunckOccupy()
                      << " head_read_complete=" << head->GetPacket()->GetTmReadComplete();
        }
        std::cout << std::endl;
    };

    if (queue->IsEmpty()) {
        logResult("queue_empty", false, nullptr);
        return false;
    }

    Ptr<const QueueDiscItem> head = queue->Peek();
    if (head == nullptr) {
        logResult("head_null", false, nullptr);
        return false;
    }

    if (head->GetPacket()->GetLocation() == Packet::Location::SRAM) {
        if (head->GetSize() > credit) {
            logResult("sram_head_credit_too_small", false, head);
            return false;
        }

        credit -= head->GetSize();
        items.emplace_back(queue->Dequeue());
        logResult("sram_head_dequeued", true, head);
        return true;
    }

    if (head->GetPacket()->GetLocation() == Packet::Location::DRAM) {
        NS_ASSERT_MSG(!m_headBundleReadRequest.IsNull(),
                      "ThemisVirtualOutputQueue::DoDequeue: head read request callback not set");
        bool blocked = m_headBundleReadRequest(ConstCast<QueueDiscItem>(head));
        logResult(blocked ? "dram_head_read_requested" : "dram_head_read_request_failed",
                  blocked,
                  head);
        return blocked;
    }

    logResult("invalid_head_location", false, head);
    NS_ABORT_MSG("ThemisVirtualOutputQueue::DoDequeue: location error");
    return false;
}

bool
ThemisVirtualOutputQueue::DoEvict(uint32_t,
                                  uint32_t,
                                  std::vector<Ptr<QueueDiscItem>>&)
{
    NS_LOG_FUNCTION(this);
    return false;
}

bool
ThemisVirtualOutputQueue::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    if (GetPrimaryQueue() == nullptr) {
        SetPrimaryQueue(CreateObjectWithAttributes<ThemisFifoQueue>(
            "MaxSize",
            QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_maxQueueSize))));
    }

    return true;
}

} // namespace ns3
