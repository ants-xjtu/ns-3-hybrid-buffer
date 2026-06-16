#include "themis-fifo-queue.h"

namespace ns3
{

NS_OBJECT_ENSURE_REGISTERED(ThemisFifoQueue);

TypeId
ThemisFifoQueue::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::ThemisFifoQueue")
            .SetParent<Queue<QueueDiscItem>>()
            .SetGroupName("TrafficControl")
            .AddConstructor<ThemisFifoQueue>()
            .AddAttribute("MaxSize",
                          "The max queue size",
                          QueueSizeValue(QueueSize("100p")),
                          MakeQueueSizeAccessor(&QueueBase::SetMaxSize, &QueueBase::GetMaxSize),
                          MakeQueueSizeChecker());
    return tid;
}

ThemisFifoQueue::ThemisFifoQueue()
{
}

ThemisFifoQueue::~ThemisFifoQueue()
{
}

bool
ThemisFifoQueue::Enqueue(Ptr<QueueDiscItem> item)
{
    return DoEnqueue(GetContainer().end(), item);
}

Ptr<QueueDiscItem>
ThemisFifoQueue::Dequeue()
{
    return DoDequeue(GetContainer().begin());
}

Ptr<QueueDiscItem>
ThemisFifoQueue::Remove()
{
    return DoRemove(GetContainer().begin());
}

Ptr<const QueueDiscItem>
ThemisFifoQueue::Peek() const
{
    return DoPeek(GetContainer().begin());
}

Ptr<QueueDiscItem>
ThemisFifoQueue::RemoveItem(Ptr<QueueDiscItem> item)
{

    for (auto it = GetContainer().begin(); it != GetContainer().end(); ++it) {
        if (*it == item) {
            return DoRemove(it);
        }
    }

    return nullptr;
}

bool
ThemisFifoQueue::ContainsItem(Ptr<QueueDiscItem> item) const
{
    for (auto it = GetContainer().begin(); it != GetContainer().end(); ++it) {
        if (*it == item) {
            return true;
        }
    }

    return false;
}

} // namespace ns3
