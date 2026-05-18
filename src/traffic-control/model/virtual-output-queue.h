#ifndef VIRTUAL_OUTPUT_QUEUE_H
#define VIRTUAL_OUTPUT_QUEUE_H

#include "dram-bundle.h"

#include "ns3/object.h"
#include "ns3/queue.h"
#include "ns3/queue-item.h"
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace ns3 
{

class VirtualOutputQueue : public Object
{
  public:
    enum class State
    {
        STABLE,
        CONGEST,
    };

    struct Stats
    {
        uint64_t nSramTotalBytes; // voq len in sram
        uint64_t nTotalBytes; // voq len
        
        uint64_t nSramTotalPackets; // voq len in sram
        uint64_t nTotalPackets; // voq len

        uint64_t nSramBufferOccupy; // sram buffer used
        uint64_t nDramBufferOccupy; // dram buffer used

        uint64_t nTotalDroppedPackets;
        uint64_t nTotalDroppedBytes;

        uint64_t nAverageTotalBytes; // average total voq len

        uint64_t nTotalEnqueuedBytes;
        uint64_t nTotalEnqueuedPackets;

        uint64_t nTotalDequeuedBytes;
        uint64_t nTotalDequeuedPackets;
        uint64_t nSramUniqueDequeuedPackets;
        uint64_t nDramUniqueDequeuedPackets;

        uint64_t nTotalArrivalBytes;
        uint64_t nTotalArrivalPackets;

        // used in BBM
        uint64_t nPeriodDequeuedBytes; // dequeued bytes in one period
        uint64_t nPeriodArrivalBytes; // arrival bytes in one period
        
        uint64_t lastRank;
        uint32_t step;

        Stats();
    };

    static TypeId GetTypeId();

    VirtualOutputQueue();
    ~VirtualOutputQueue();

    const Stats& GetStats();

    void SetMaxQueueSize(uint64_t size);
    uint64_t GetMaxQueueSize() const;

    void SetAverageFactor(double factor);
    double GetAverageFactor() const;

    void SetSramOnlyFlag(bool flag);
    bool GetSramOnlyFlag() const;

    void SetEvictHighTh(uint64_t th);
    uint64_t GetEvictHighTh();

    void SetEvictLowTh(uint64_t th);
    uint64_t GetEvictLowTh();

    void SetState(State state);
    State GetState() const;

    void SetId(uint32_t id);
    uint32_t GetId() const;

    uint64_t GetNSramTotalBytes() const;
    uint64_t GetNTotalBytes() const;
    uint64_t GetNDramTotalBytes() const;

    uint64_t GetNSramTotalPackets() const;
    uint64_t GetNTotalPackets() const;
    uint64_t GetNDramTotalPackets() const;

    uint64_t GetNSramBufferOccupy() const;
    uint64_t GetNDramBufferOccupy() const;

    uint64_t GetNTotalDroppedPackets() const;
    uint64_t GetNTotalDroppedBytes() const;

    uint64_t GetAverageTotalBytes() const;
    void UpdateAgerageTotalBytes();

    uint64_t GetNTotalEnqueuedBytes() const;
    uint64_t GetNTotalEnqueuedPackets() const;

    uint64_t GetNTotalDequeuedBytes() const;
    uint64_t GetNTotalDequeuedPackets() const;
    uint64_t GetNSramUniqueDequeuedPackets() const;
    uint64_t GetNDramUniqueDequeuedPackets() const;

    uint64_t GetNTotalArrivalBytes() const;
    uint64_t GetNTotalArrivalPackets() const;

    uint64_t GetNPeriodDequeudBytes() const;
    void ClearNPeriodDequeuedBytes();

    uint64_t GetNPeriodArrivalBytes() const;
    void ClearNPeriodArrivalBytes();

    void DropBeforeEnqueue(Ptr<QueueDiscItem> item);
    void DropBufferedSramItem(Ptr<QueueDiscItem> item);
    void DropBufferedDramItem(Ptr<QueueDiscItem> item, bool removeDramBuffer);
    bool Enqueue(Ptr<QueueDiscItem> item);
    bool Dequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items);
    bool Evict(uint32_t chunkSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>>& items);
    void MoveItemToDram(Ptr<QueueDiscItem> item, bool newDramBuffer);
    void MoveItemToSram(Ptr<QueueDiscItem> item, bool removeDramBuffer);
    void AttachDramBundle(Ptr<DramBundle> bundle);

    using InternalQueue = Queue<QueueDiscItem>;
    void SetPrimaryQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetPrimaryQueue() const;

    void SetDramBundle(Ptr<DramBundle> bundle);
    Ptr<DramBundle> GetDramBundle() const;

    void SetLastRank(uint64_t rank);
    uint64_t GetLastRank() const;

    void SetStep(uint32_t step);
    uint32_t GetStep() const;

    static inline const State DEFAULT_STATE = State::STABLE;
    static inline const uint64_t DEFAULT_MAX_QUEUE_SIZE = 75 << 20; // 75MB
    static inline const uint64_t DEFAULT_EVICT_HIGH_TH = 256 << 10; // 256KB
    static inline const uint64_t DEFAULT_EVICT_LOW_TH = 64 << 10; // 64KB
    static inline const double DEFAULT_AVERAGE_FACTOR = 1 >> 4; // 1 / 16
  protected:
    void DoInitialize() override;
    void DoDispose() override;

    Ptr<InternalQueue> m_primaryQueue;

    Stats m_stats;

    // attributes
    uint32_t m_id;
    uint64_t m_maxQueueSize; // drop tail threshold
    double m_averageFactor; // used to compute average queue length
    bool m_sramOnly; // if this queue should reside on SRAM

    // used in eviction
    State m_state;
    uint64_t m_evictHighTh;
    uint64_t m_evictLowTh;

    Ptr<DramBundle> m_lastDramBundle;
    std::unordered_set<uint64_t> m_seenDequeuePacketUids;
  private:
    virtual bool CheckConfig() = 0;

    virtual bool DoEnqueue(Ptr<QueueDiscItem> item) = 0;
    virtual bool DoDequeue(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items) = 0;
    virtual bool DoEvict(uint32_t chunckSize, uint32_t maxChunckNum, std::vector<Ptr<QueueDiscItem>> &items) = 0;

    // trace voq status
    TracedCallback<uint32_t> m_tracePacketDropped;
    TracedCallback<uint32_t> m_tracePacketEnqueued;
    TracedCallback<uint32_t> m_tracePacketDequeued;
    TracedCallback<uint32_t> m_tracePacketEvicted;
};

} // namespace ns3

#endif /* VIRTUAL_OUTPUT_QUEUE_H */
