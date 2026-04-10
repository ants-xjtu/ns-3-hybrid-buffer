#ifndef MATRIX_UDP_APPLICATION_H
#define MATRIX_UDP_APPLICATION_H

#include "traffic-matrix-app-helper.h"

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/data-rate.h"
#include "ns3/event-id.h"
#include "ns3/ptr.h"

namespace ns3
{

class Packet;
class Socket;

namespace hb
{

class MatrixUdpApplication : public Application
{
  public:
    static TypeId GetTypeId();

    MatrixUdpApplication();
    ~MatrixUdpApplication() override;

    void SetRemote(const Address& peer);
    void SetPacketSize(uint32_t pktSize);
    void AddInterval(Time startTime, Time stopTime, DataRate rate);

  protected:
    void DoDispose() override;

  private:
    void StartApplication() override;
    void StopApplication() override;

    void ScheduleInterval(uint32_t index);
    void BeginInterval(uint32_t index);
    void EndInterval();
    void ScheduleNextTx();
    void SendPacket();
    void CancelSendEvent();

    Ptr<Socket> m_socket;
    Address m_peer;
    uint32_t m_pktSize;
    std::vector<MatrixUdpRateInterval> m_intervals;
    uint32_t m_currentInterval;
    bool m_intervalActive;
    DataRate m_currentRate;
    EventId m_intervalEvent;
    EventId m_sendEvent;
};

} // namespace hb

} // namespace ns3

#endif
