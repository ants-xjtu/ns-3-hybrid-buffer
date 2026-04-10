#include "matrix-udp-application.h"

#include "ns3/address.h"
#include "ns3/data-rate.h"
#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/nstime.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/socket-factory.h"
#include "ns3/type-id.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/uinteger.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("MatrixUdpApplication");
NS_OBJECT_ENSURE_REGISTERED(MatrixUdpApplication);

TypeId
MatrixUdpApplication::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::hb::MatrixUdpApplication")
            .SetParent<Application>()
            .SetGroupName("Applications")
            .AddConstructor<MatrixUdpApplication>()
            .AddAttribute("PacketSize",
                          "UDP packet size in bytes.",
                          UintegerValue(1000),
                          MakeUintegerAccessor(&MatrixUdpApplication::m_pktSize),
                          MakeUintegerChecker<uint32_t>(1));
    return tid;
}

MatrixUdpApplication::MatrixUdpApplication()
    : m_socket(nullptr),
      m_pktSize(1000),
      m_currentInterval(0),
      m_intervalActive(false),
      m_currentRate(DataRate("1bps"))
{
}

MatrixUdpApplication::~MatrixUdpApplication() = default;

void
MatrixUdpApplication::SetRemote(const Address& peer)
{
    m_peer = peer;
}

void
MatrixUdpApplication::SetPacketSize(uint32_t pktSize)
{
    m_pktSize = pktSize;
}

void
MatrixUdpApplication::AddInterval(Time startTime, Time stopTime, DataRate rate)
{
    NS_ABORT_MSG_IF(stopTime <= startTime, "MatrixUdpApplication interval must have positive length");
    NS_ABORT_MSG_IF(rate.GetBitRate() == 0, "MatrixUdpApplication only accepts positive-rate intervals");
    m_intervals.push_back({startTime, stopTime, rate});
}

void
MatrixUdpApplication::DoDispose()
{
    CancelSendEvent();
    Simulator::Cancel(m_intervalEvent);
    m_socket = nullptr;
    Application::DoDispose();
}

void
MatrixUdpApplication::StartApplication()
{
    NS_ABORT_MSG_IF(m_peer.IsInvalid(), "MatrixUdpApplication requires a remote address");
    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
        const int ret = m_socket->Bind();
        if (ret == -1)
        {
            NS_FATAL_ERROR("MatrixUdpApplication failed to bind UDP socket");
        }
        m_socket->Connect(m_peer);
        m_socket->SetAllowBroadcast(true);
        m_socket->ShutdownRecv();
    }

    if (m_intervals.empty())
    {
        return;
    }

    ScheduleInterval(0);
}

void
MatrixUdpApplication::StopApplication()
{
    CancelSendEvent();
    Simulator::Cancel(m_intervalEvent);
    m_intervalActive = false;
    if (m_socket)
    {
        m_socket->Close();
    }
}

void
MatrixUdpApplication::ScheduleInterval(uint32_t index)
{
    if (index >= m_intervals.size())
    {
        return;
    }

    m_currentInterval = index;
    const Time now = Simulator::Now();
    const Time startTime = m_intervals[index].startTime;
    const Time delay = startTime > now ? startTime - now : Seconds(0);
    m_intervalEvent = Simulator::Schedule(delay, &MatrixUdpApplication::BeginInterval, this, index);
}

void
MatrixUdpApplication::BeginInterval(uint32_t index)
{
    if (index >= m_intervals.size())
    {
        return;
    }

    const auto& interval = m_intervals[index];
    if (Simulator::Now() >= interval.stopTime)
    {
        ScheduleInterval(index + 1);
        return;
    }

    m_currentInterval = index;
    m_currentRate = interval.rate;
    m_intervalActive = true;
    ScheduleNextTx();
    m_intervalEvent = Simulator::Schedule(interval.stopTime - Simulator::Now(),
                                          &MatrixUdpApplication::EndInterval,
                                          this);
}

void
MatrixUdpApplication::EndInterval()
{
    CancelSendEvent();
    m_intervalActive = false;
    ScheduleInterval(m_currentInterval + 1);
}

void
MatrixUdpApplication::ScheduleNextTx()
{
    if (!m_intervalActive)
    {
        return;
    }

    const double seconds = static_cast<double>(m_pktSize * 8) / m_currentRate.GetBitRate();
    m_sendEvent = Simulator::Schedule(Seconds(seconds), &MatrixUdpApplication::SendPacket, this);
}

void
MatrixUdpApplication::SendPacket()
{
    if (!m_intervalActive || !m_socket)
    {
        return;
    }

    const auto& interval = m_intervals[m_currentInterval];
    if (Simulator::Now() >= interval.stopTime)
    {
        return;
    }

    Ptr<Packet> packet = Create<Packet>(m_pktSize);
    const int actual = m_socket->Send(packet);
    if (actual != static_cast<int>(m_pktSize))
    {
        NS_LOG_WARN("MatrixUdpApplication short send: " << actual << " vs " << m_pktSize);
    }

    ScheduleNextTx();
}

void
MatrixUdpApplication::CancelSendEvent()
{
    if (m_sendEvent.IsRunning())
    {
        Simulator::Cancel(m_sendEvent);
    }
}

} // namespace hb

} // namespace ns3
