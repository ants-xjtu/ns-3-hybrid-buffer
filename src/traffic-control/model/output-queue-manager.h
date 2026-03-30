#ifndef OUTPUT_QUEUE_MANAGER_H
#define OUTPUT_QUEUE_MANAGER_H

#include "ns3/packet.h"
#include "ns3/object-factory.h"
#include "ns3/queue-disc.h"
#include "ns3/queue-item.h"
#include "ns3/node.h"

#include <cstdint>

namespace ns3
{

/**
 * \ingroup traffic-control
 *
 * Output Queue Manager in router, operating with a set of queues of one port
 *
 */
class OutputQueueManager : public Object
{
  public:
    struct Stats 
    {
        uint64_t egressBufferOccupy;

        Stats();
    };

    const Stats& GetStats();

    static TypeId GetTypeId();
  
    OutputQueueManager();
    ~OutputQueueManager() override;

    // Delete copy constructor
    OutputQueueManager(const OutputQueueManager&) = delete;
    OutputQueueManager& operator=(const OutputQueueManager&) = delete;
  
    void SetRootQueueDisc(Ptr<QueueDisc> queueDisc);

    Ptr<QueueDisc> GetRootQueueDisc();

    void SetPortId(uint32_t portId);
    uint32_t GetPortId() const;

    bool Enqueue(Ptr<QueueDiscItem> item);

    void CreditRequest();
    void CreditGrant();

    void SetCreditSize(uint32_t size);
    uint32_t GetCreditSize() const;

    void SetEgressBufferSize(uint64_t size);
    uint64_t GetEgressBufferSize() const;

    uint64_t GetEgressBufferOccupy() const;
    uint64_t GetEgressBufferRemain() const;

    void Run();

    using SendCreditCallback = Callback<void, uint32_t, uint32_t, uint32_t&>;
    void SetSendCreditCallback(SendCreditCallback func);
    
    static const inline uint64_t DEFAULT_EGRESS_BUFFER_SIZE = 32 << 10; // 32KB
    static const inline uint32_t DEFAULT_CREDIT_SIZE = 8 << 10; // 8KB
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void PacketDequeued(Ptr<const QueueDiscItem> item);

    uint32_t m_portId;
    uint32_t m_creditSize;

    uint64_t m_egressBufferSize;
    
    Stats m_stats;

    Ptr<QueueDisc> m_queueDisc;
    SendCreditCallback m_sendCredit;

    TracedCallback<uint32_t> m_traceEgressBufferUsage;
};

}; // namespace ns3


#endif /* OUTPUT_QUEUE_MANAGER_H */