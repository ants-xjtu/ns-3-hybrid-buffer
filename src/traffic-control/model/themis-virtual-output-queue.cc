#include "themis-virtual-output-queue.h"

#include "themis-fifo-queue.h"

#include "ns3/log.h"
#include "ns3/object-factory.h"
#include "ns3/packet.h"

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

    if (queue->IsEmpty()) {
        return false;
    }

    Ptr<const QueueDiscItem> head = queue->Peek();
    if (head == nullptr) {
        return false;
    }

    if (head->GetPacket()->GetLocation() == Packet::Location::SRAM) {
        if (head->GetSize() > credit) {
            return false;
        }

        credit -= head->GetSize();
        items.emplace_back(queue->Dequeue());
        return true;
    }

    if (head->GetPacket()->GetLocation() == Packet::Location::DRAM) {
        NS_ASSERT_MSG(!m_headBundleReadRequest.IsNull(),
                      "ThemisVirtualOutputQueue::DoDequeue: head read request callback not set");
        bool blocked = m_headBundleReadRequest(ConstCast<QueueDiscItem>(head));
        return blocked;
    }

    NS_ASSERT_MSG(false, "ThemisVirtualOutputQueue::DoDequeue: location error");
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
