#ifndef VIRTUAL_OUTPUT_QUEUE_H
#define VIRTUAL_OUTPUT_QUEUE_H

#include "ns3/object.h"
#include "ns3/queue.h"
#include "ns3/queue-item.h"
#include <cstdint>

namespace ns3 
{

class VirtualOutputQueue : public Object
{
  public:
    enum State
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

        uint64_t nTotalArrivalBytes;
        uint64_t nTotalArrivalPackets;

        uint64_t nDequeuedBytes; // dequeued bytes in one period
        uint64_t nArrivalBytes; // arrival bytes in one period

        Stats();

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

        uint64_t GetNTotalEnqueuedBytes() const;
        uint64_t GetNTotalEnqueuedPackets() const;

        uint64_t GetNTotalDequeuedBytes() const;
        uint64_t GetNTotalDequeuedPackets() const;

        uint64_t GetNTotalArrivalBytes() const;
        uint64_t GetNTotalArrivalPackets() const;

        uint64_t GetNDequeudBytes() const;
        uint64_t GetNArrivalBytes() const;
    };

    static TypeId GetTypeId();

    VirtualOutputQueue();
    ~VirtualOutputQueue();

    const Stats& GetStats();

    void SetState(State state);
    State GetState() const;

    void DropBeforeEnqueue(Ptr<QueueDiscItem> item);
    bool Enqueue(Ptr<QueueDiscItem> item);
    bool Dequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued);
    bool Evict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted);

    using InternalQueue = Queue<QueueDiscItem>;
    void SetPrimaryQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetPrimaryQueue() const;

    void SetMaxSize(QueueSize size);
    QueueSize GetMaxSize() const;

    void UpdateAgerageQueueLength(double alpha);
    void ClearDequeuedBytes();
    void ClearArrivalBytes();

    virtual uint64_t GetEvictBatchSize();
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    virtual bool CheckConfig() = 0;  

    virtual bool DoEnqueue(Ptr<QueueDiscItem> item) = 0;
    virtual bool DoDequeue(uint64_t &credit, std::vector<Ptr<QueueDiscItem>> &packetDequeued) = 0;
    virtual bool DoEvict(uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted) = 0;

    Ptr<InternalQueue> m_primaryQueue;

    Stats m_stats;
    State m_state;
    QueueSize m_maxSize;

    // trace voq status
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePacketDropped;
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePacketEnqueued;
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePacketDequeued;
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePacketEvicted;
};

} // namespace ns3

#endif /* VIRTUAL_OUTPUT_QUEUE_H */