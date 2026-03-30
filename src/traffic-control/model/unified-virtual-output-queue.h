#ifndef UNIFIED_VIRTUAL_OUTPUT_QUEUE_H
#define UNIFIED_VIRTUAL_OUTPUT_QUEUE_H

#include "virtual-output-queue.h"
#include "ns3/object.h"
#include "ns3/queue.h"
#include "ns3/queue-item.h"
#include <cstdint>

namespace ns3 
{

class UnifiedVirtualOutputQueue : public VirtualOutputQueue
{
  public:
    static TypeId GetTypeId();

    UnifiedVirtualOutputQueue();
    ~UnifiedVirtualOutputQueue();

    using InternalQueue = Queue<QueueDiscItem>;
    void SetEvictQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetEvictQueue() const;
  protected:
    void DoDispose() override;
  private:
    bool CheckConfig() override;

    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    bool DoDequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items) override;
    bool DoEvict(uint32_t chunckSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>>& items) override;

    Ptr<InternalQueue> m_evictQueue;
};

} // namespace ns3

#endif /* UNIFIED_VIRTUAL_OUTPUT_QUEUE_H */