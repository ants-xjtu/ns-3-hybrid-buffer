#ifndef VIRTUAL_OUTPUT_QUEUE_MANAGER_H
#define VIRTUAL_OUTPUT_QUEUE_MANAGER_H

#include "virtual-output-queue.h"

#include "ns3/object.h"
#include "ns3/node.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ns3 
{

class VirtualOutputQueueManager : public Object
{
  public:
    enum QueueType {
      HYBRID,
      UNIFIED
    };

    static std::string ToString(QueueType type);

    static TypeId GetTypeId();

    void SetNPort(uint32_t nPort);

    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);

    uint32_t GetNPriority() const;

    void SetMaxSize(QueueSize size);
    QueueSize GetMaxSize() const;

    using InternalQueue = VirtualOutputQueue;
    void AddInternalQueue(uint32_t port, uint32_t prio, Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetInternalQueue(uint32_t port, uint32_t prio) const;

    uint64_t GetNTotalBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNSramTotalBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNDramTotalBytes(uint32_t port, uint32_t prio) const;

    uint64_t GetNSramBufferOccupy(uint32_t port, uint32_t prio) const;
    uint64_t GetNDramBufferOccupy(uint32_t port, uint32_t prio) const;

    uint64_t GetNTotalDroppedPackets(uint32_t port, uint32_t prio) const;
    uint64_t GetNTotalDroppedBytes(uint32_t port, uint32_t prio) const;

    uint64_t GetNTotalEnqueuedBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNTotalEnqueuedPackets(uint32_t port, uint32_t prio) const;

    uint64_t GetNTotalDequeuedBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNTotalDequeuedPackets(uint32_t port, uint32_t prio) const;

    uint64_t GetNTotalArrivalBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNTotalArrivalPackets(uint32_t port, uint32_t prio) const;

    uint64_t GetNDequeudBytes(uint32_t port, uint32_t prio) const;
    uint64_t GetNArrivalBytes(uint32_t port, uint32_t prio) const;

    void SetState(uint32_t port, uint32_t prio, VirtualOutputQueue::State state);
    VirtualOutputQueue::State GetState(uint32_t port, uint32_t prio) const;

    void DropBeforeEnqueue(Ptr<QueueDiscItem> item);

    void Enqueue(Ptr<QueueDiscItem> item);

    bool Dequeue(uint32_t port, uint64_t &credit, std::vector<Ptr<QueueDiscItem>>& items);

    bool TryEvictOneBatch(uint32_t port, uint32_t prio, uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted);

    void Run(uint32_t port, uint64_t credit);

    void Evict();

    void UpdateAgerageQueueLength(double alpha);
    uint64_t GetAverageTotalBytes(uint32_t port, uint32_t prio) const;

    void ClearDequeuedBytes(uint32_t port, uint32_t prio);
    void ClearArrivalBytes(uint32_t port, uint32_t prio);

    using SendCallback = Callback<void, uint32_t, std::vector<Ptr<QueueDiscItem>>&>;
    void SetSendCallback(SendCallback func);

    using EvictCallback = Callback<void, std::vector<Ptr<QueueDiscItem>>&>;
    void SetEvictCallback(EvictCallback func);

    using EnqueueCallback = Callback<void, uint32_t, Ptr<QueueDiscItem>>;
    void SetEnqueueCallback(EnqueueCallback func);

    void SetQueueType(QueueType type);
    QueueType GetQueueType() const;
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    void PacketDropped(Ptr<const QueueDiscItem> item);
    void PacketEnqueued(Ptr<const QueueDiscItem> item);
    void PacketDequeued(Ptr<const QueueDiscItem> item);
    void PacketEvicted(Ptr<const QueueDiscItem> item);

    std::vector<std::vector<std::vector<Ptr<InternalQueue>>>> m_voq;

    uint32_t m_nPort;
    uint32_t m_nPriority;

    QueueSize m_maxSize;

    SendCallback m_send;
    EvictCallback m_evict;
    EnqueueCallback m_enqueueCallback;

    QueueType m_queueType;
    
    // trace per voq status
    TracedCallback<uint32_t, uint32_t, Ptr<const Node>> m_tracePacketDropped;
    TracedCallback<uint32_t, uint32_t, Ptr<const Node>> m_tracePacketEnqueued;
    TracedCallback<uint32_t, uint32_t, Ptr<const Node>> m_tracePacketDequeued;
    TracedCallback<uint32_t, uint32_t, Ptr<const Node>> m_tracePacketEvicted;
};

} // namespace ns3

#endif /* VIRTUAL_OUTPUT_QUEUE_MANAGER_H */