#ifndef HYBRID_VIRTUAL_OUTPUT_QUEUE_H
#define HYBRID_VIRTUAL_OUTPUT_QUEUE_H

#include "virtual-output-queue.h"
#include "ns3/object.h"
#include "ns3/queue.h"
#include "ns3/queue-item.h"
#include <cstdint>

namespace ns3 
{

class HybridVirtualOutputQueue : public VirtualOutputQueue
{
  public:
    static TypeId GetTypeId();

    HybridVirtualOutputQueue();
    ~HybridVirtualOutputQueue();

    using InternalQueue = Queue<QueueDiscItem>;
    void SetSecondaryQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetSecondaryQueue() const;

    uint64_t GetEvictBatchSize() override;
  protected:
    void DoDispose() override;
  private:
    bool CheckConfig() override;

    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    bool DoDequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued) override;
    bool DoEvict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted) override;

    Ptr<InternalQueue> m_secondaryQueue;
};

} // namespace ns3

#endif /* HYBRID_VIRTUAL_OUTPUT_QUEUE_H */