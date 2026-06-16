#include "output-queue-disc.h"

#include "ns3/drop-tail-queue.h"
#include "ns3/log.h"
#include "ns3/object-factory.h"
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

NS_LOG_COMPONENT_DEFINE("OutputQueueDisc");

NS_OBJECT_ENSURE_REGISTERED(OutputQueueDisc);

TypeId
OutputQueueDisc::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OutputQueueDisc")
            .SetParent<QueueDisc>()
            .SetGroupName("TrafficControl")
            .AddConstructor<OutputQueueDisc>()
            .AddAttribute("MaxSize",
                          "The max queue size",
                          QueueSizeValue(QueueSize("1000p")),
                          MakeQueueSizeAccessor(&QueueDisc::SetMaxSize, &QueueDisc::GetMaxSize),
                          MakeQueueSizeChecker());
    return tid;
}

OutputQueueDisc::OutputQueueDisc()
    : QueueDisc(QueueDiscSizePolicy::SINGLE_INTERNAL_QUEUE)
{
    NS_LOG_FUNCTION(this);
}

OutputQueueDisc::~OutputQueueDisc()
{
    NS_LOG_FUNCTION(this);
}

bool
OutputQueueDisc::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);

    if (GetCurrentSize() + item > GetMaxSize())
    {
        // std::cout << Simulator::Now() << " queue disc drop: " << GetCurrentSize() << ", " << item->GetSize() << ", " << GetMaxSize() << std::endl;
        NS_LOG_LOGIC("Queue full -- dropping pkt");
        DropBeforeEnqueue(item, LIMIT_EXCEEDED_DROP);
        return false;
    }

    bool retval = GetInternalQueue(0)->Enqueue(item);

    // If Queue::Enqueue fails, QueueDisc::DropBeforeEnqueue is called by the
    // internal queue because QueueDisc::AddInternalQueue sets the trace callback

    NS_LOG_LOGIC("Number packets " << GetInternalQueue(0)->GetNPackets());
    NS_LOG_LOGIC("Number bytes " << GetInternalQueue(0)->GetNBytes());

    return retval;
}

Ptr<QueueDiscItem>
OutputQueueDisc::DoDequeue()
{
    NS_LOG_FUNCTION(this);

    Ptr<const QueueDiscItem> item = GetInternalQueue(0)->Peek();

    if (!item)
    {
        NS_LOG_LOGIC("Queue empty");
        return nullptr;
    }

    // whether packet exist in prefetch buffer
    if (!item->GetPacket()->GetTmReadComplete())
    {
        if (HbStallTraceNow())
        {
            static uint64_t blockedPrints = 0;
            if (blockedPrints < 200000)
            {
                ++blockedPrints;
                std::cout << "[HB_STALL] oq-head-blocked"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds()
                          << " uid=" << item->GetPacket()->GetUid()
                          << " port=" << item->GetPacket()->GetTmDstPort()
                          << " bundle=" << item->GetPacket()->GetDramBundleId()
                          << " offset=" << item->GetPacket()->GetDramBundleOffset()
                          << " chunks=" << item->GetPacket()->GetWcacheChunckOccupy()
                          << " queue_packets=" << GetInternalQueue(0)->GetNPackets()
                          << " queue_bytes=" << GetInternalQueue(0)->GetNBytes()
                          << std::endl;
            }
        }
        NS_LOG_LOGIC("Packet has not fetched from MMU");
        return nullptr;
    }

    return GetInternalQueue(0)->Dequeue();
}

Ptr<const QueueDiscItem>
OutputQueueDisc::DoPeek()
{
    NS_LOG_FUNCTION(this);

    Ptr<const QueueDiscItem> item = GetInternalQueue(0)->Peek();

    if (!item)
    {
        NS_LOG_LOGIC("Queue empty");
        return nullptr;
    }

    return item;
}

bool
OutputQueueDisc::CheckConfig()
{
    NS_LOG_FUNCTION(this);
    if (GetNQueueDiscClasses() > 0)
    {
        NS_LOG_ERROR("OutputQueueDisc cannot have classes");
        return false;
    }

    if (GetNPacketFilters() > 0)
    {
        NS_LOG_ERROR("OutputQueueDisc needs no packet filter");
        return false;
    }

    if (GetNInternalQueues() == 0)
    {
        // add a DropTail queue
        AddInternalQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    if (GetNInternalQueues() != 1)
    {
        NS_LOG_ERROR("OutputQueueDisc needs 1 internal queue");
        return false;
    }

    return true;
}

void
OutputQueueDisc::InitializeParams()
{
    NS_LOG_FUNCTION(this);
}

} // namespace ns3
