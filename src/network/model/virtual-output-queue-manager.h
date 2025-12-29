#ifndef VIRTUAL_OUTPUT_QUEUE_MANAGER_H
#define VIRTUAL_OUTPUT_QUEUE_MANAGER_H

#include "ns3/object.h"
#include "virtual-output-queue.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace ns3 
{

class VirtualOutputQueueManager : public Object
{
  public:
    static TypeId GetTypeId();

    void SetNPort(uint32_t nPort);

    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);

    uint32_t GetNPriority() const;

    void SetMaxSize(QueueSize size);
    QueueSize GetMaxSize() const;

    using InternalQueue = VirtualOutputQueue;
    void AddInternalQueue(uint32_t port, uint32_t prio, Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetInternalQueue(uint32_t port, uint32_t prio);

    void DropBeforeEnqueue(Ptr<QueueDiscItem> item);

    void Enqueue(Ptr<QueueDiscItem> item);

    bool Dequeue(uint32_t port, uint64_t &credit, std::vector<Ptr<QueueDiscItem>>& items);

    void Run(uint32_t port, uint64_t credit);

    void Evict();

    using SendCallback = Callback<void, uint32_t, std::vector<Ptr<QueueDiscItem>>>;
    void SetSendCallback(SendCallback func);

    using EnqueueCallback = Callback<void, uint32_t>;
    void SetEnqueueCallback(EnqueueCallback func);
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    std::vector<std::vector<std::vector<Ptr<InternalQueue>>>> m_voq;
    
    uint32_t m_nPort;
    uint32_t m_nPriority;

    QueueSize m_maxSize;

    SendCallback m_send;
    EnqueueCallback m_enqueueCallback;
};

} // namespace ns3

#endif /* VIRTUAL_OUTPUT_QUEUE_MANAGER_H */