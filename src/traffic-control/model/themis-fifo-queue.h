#ifndef THEMIS_FIFO_QUEUE_H
#define THEMIS_FIFO_QUEUE_H

#include "ns3/queue-item.h"
#include "ns3/queue.h"

namespace ns3
{

class ThemisFifoQueue : public Queue<QueueDiscItem>
{
  public:
    static TypeId GetTypeId();

    ThemisFifoQueue();
    ~ThemisFifoQueue() override;

    bool Enqueue(Ptr<QueueDiscItem> item) override;
    Ptr<QueueDiscItem> Dequeue() override;
    Ptr<QueueDiscItem> Remove() override;
    Ptr<const QueueDiscItem> Peek() const override;

    Ptr<QueueDiscItem> RemoveItem(Ptr<QueueDiscItem> item);
    bool ContainsItem(Ptr<QueueDiscItem> item) const;

  private:
    using Queue<QueueDiscItem>::DoDequeue;
    using Queue<QueueDiscItem>::DoEnqueue;
    using Queue<QueueDiscItem>::DoPeek;
    using Queue<QueueDiscItem>::DoRemove;
    using Queue<QueueDiscItem>::GetContainer;
};

} // namespace ns3

#endif /* THEMIS_FIFO_QUEUE_H */
