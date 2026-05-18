#ifndef HYBRID_BUFFER_INCREMENTAL_UDP_APPLICATION_H
#define HYBRID_BUFFER_INCREMENTAL_UDP_APPLICATION_H

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/ptr.h"

namespace ns3
{

class Packet;
class Socket;

namespace hb
{

class IncrementalUdpApplication : public Application
{
  public:
    static TypeId GetTypeId();

    IncrementalUdpApplication();
    ~IncrementalUdpApplication() override;

    void SetRemote(const Address& peer);
    void SetPacketSize(uint32_t pktSize);
    void AddBytes(uint64_t bytes);
    uint64_t GetPendingBytes() const;
    uint64_t GetTotalSentBytes() const;

  protected:
    void DoDispose() override;

  private:
    void StartApplication() override;
    void StopApplication() override;

    void ScheduleSend();
    void TrySend();
    void HandleSend(Ptr<Socket> socket, uint32_t available);
    void CancelSendEvent();

    Ptr<Socket> m_socket;
    Address m_peer;
    uint32_t m_pktSize;
    uint64_t m_pendingBytes;
    uint64_t m_totalSentBytes;
    EventId m_sendEvent;
    Ptr<Packet> m_unsentPacket;
    bool m_running;
};

} // namespace hb

} // namespace ns3

#endif
