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
    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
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

    void Run();

    using SendCreditCallback = Callback<void, int, uint64_t>;
    void SetSendCreditCallback(SendCreditCallback func);
    
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void PacketDequeued(Ptr<const QueueDiscItem> item);

    Ptr<QueueDisc> m_queueDisc;
    uint32_t m_portId;
    SendCreditCallback m_sendCredit;
    
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePortSend;
    TracedCallback<Ptr<const QueueDiscItem>> m_tracePacketDequeued; 
};

}; // namespace ns3


#endif /* OUTPUT_QUEUE_MANAGER_H */