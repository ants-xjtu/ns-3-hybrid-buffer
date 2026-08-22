#ifndef VIRTUAL_OUTPUT_QUEUE_MANAGER_H
#define VIRTUAL_OUTPUT_QUEUE_MANAGER_H

#include "dram-bundle.h"
#include "virtual-output-queue.h"

#include "ns3/object.h"
#include "ns3/node.h"

#include <cstdint>
#include <vector>

namespace ns3 
{

class VirtualOutputQueueManager : public Object
{
  public:
    using State = VirtualOutputQueue::State;
    using Stats = VirtualOutputQueue::Stats;

    static TypeId GetTypeId();

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    using InternalQueue = VirtualOutputQueue;
    void AddInternalQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetInternalQueue(uint32_t id) const;

    uint64_t GetNTotalBytes(uint32_t id) const;
    uint64_t GetNSramTotalBytes(uint32_t id) const;
    uint64_t GetNDramTotalBytes(uint32_t id) const;

    uint64_t GetNTotalPackets(uint32_t id) const;
    uint64_t GetNSramTotalPackets(uint32_t id) const;
    uint64_t GetNDramTotalPackets(uint32_t id) const;

    uint64_t GetNSramBufferOccupy(uint32_t id) const;
    uint64_t GetNDramBufferOccupy(uint32_t id) const;

    uint64_t GetNTotalDroppedPackets(uint32_t id) const;
    uint64_t GetNTotalDroppedBytes(uint32_t id) const;

    uint64_t GetAverageTotalBytes(uint32_t id) const;
    void UpdateAgerageTotalBytes(uint32_t id);

    uint64_t GetNTotalEnqueuedBytes(uint32_t id) const;
    uint64_t GetNTotalEnqueuedPackets(uint32_t id) const;

    uint64_t GetNTotalDequeuedBytes(uint32_t id) const;
    uint64_t GetNTotalDequeuedPackets(uint32_t id) const;
    uint64_t GetNSramUniqueDequeuedPackets(uint32_t id) const;
    uint64_t GetNDramUniqueDequeuedPackets(uint32_t id) const;

    uint64_t GetNTotalArrivalBytes(uint32_t id) const;
    uint64_t GetNTotalArrivalPackets(uint32_t id) const;

    uint64_t GetNPeriodDequeudBytes(uint32_t id) const;
    void ClearNPeriodDequeuedBytes(uint32_t id);

    uint64_t GetNPeriodArrivalBytes(uint32_t id) const;
    void ClearNPeriodArrivalBytes(uint32_t id);

    Ptr<DramBundle> GetDramBundle(uint32_t id) const;
    void SetDramBundle(uint32_t id, Ptr<DramBundle> bundle);

    void DropBeforeEnqueue(Ptr<QueueDiscItem> item, uint32_t id);
    void Enqueue(Ptr<QueueDiscItem> item, uint32_t id);

    void SetNVOQ(uint32_t num);
    uint32_t GetNVOQ() const;

    void SetLastRank(uint32_t id, uint64_t rank);
    uint64_t GetLastRank(uint32_t id) const;

    void SetStep(uint32_t id, uint32_t step);
    uint64_t GetStep(uint32_t id) const;

    const Stats& GetStats(uint32_t id);

    void SetState(uint32_t id, State state);
    State GetState(uint32_t id) const;
    uint32_t GetNCongestedVOQ() const;

    void SetMaxQueueSize(uint32_t id, uint64_t size);
    uint64_t GetMaxQueueSize(uint32_t id) const;

    void SetAverageFactor(uint32_t id, double factor);
    double GetAverageFactor(uint32_t id) const;

    void SetSramOnlyFlag(uint32_t id, bool flag);
    bool GetSramOnlyFlag(uint32_t id) const;

    void SetEvictHighTh(uint32_t id, uint64_t th);
    uint64_t GetEvictHighTh(uint32_t id);

    void SetEvictLowTh(uint32_t id, uint64_t th);
    uint64_t GetEvictLowTh(uint32_t id);

    static const inline uint32_t MAX_VOQ_NUM = 128 << 10; // 128K voqs
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    void PacketDropped(uint32_t id);
    void PacketEnqueued(uint32_t id);
    void PacketDequeued(uint32_t id);
    void PacketEvicted(uint32_t id);

    std::vector<Ptr<VirtualOutputQueue>> m_voqTable;

    uint32_t m_nVOQ;
    uint32_t m_nCongestedVOQ = 0;

    // trace per voq status
    TracedCallback<uint32_t, Ptr<const Node>> m_tracePacketDropped;
    TracedCallback<uint32_t, Ptr<const Node>> m_tracePacketEnqueued;
    TracedCallback<uint32_t, Ptr<const Node>> m_tracePacketDequeued;
    TracedCallback<uint32_t, Ptr<const Node>> m_tracePacketEvicted;
    TracedCallback<uint32_t, Ptr<const Node>> m_traceCongestedVoqCount;
};

} // namespace ns3

#endif /* VIRTUAL_OUTPUT_QUEUE_MANAGER_H */