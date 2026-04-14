#include "incremental-udp-application.h"

#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/type-id.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/uinteger.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("IncrementalUdpApplication");
NS_OBJECT_ENSURE_REGISTERED(IncrementalUdpApplication);

TypeId
IncrementalUdpApplication::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::hb::IncrementalUdpApplication")
            .SetParent<Application>()
            .SetGroupName("Applications")
            .AddConstructor<IncrementalUdpApplication>()
            .AddAttribute("PacketSize",
                          "UDP packet payload size in bytes.",
                          UintegerValue(1000),
                          MakeUintegerAccessor(&IncrementalUdpApplication::m_pktSize),
                          MakeUintegerChecker<uint32_t>(1));
    return tid;
}

IncrementalUdpApplication::IncrementalUdpApplication()
    : m_socket(nullptr),
      m_pktSize(1000),
      m_pendingBytes(0),
      m_totalSentBytes(0),
      m_unsentPacket(nullptr),
      m_running(false)
{
}

IncrementalUdpApplication::~IncrementalUdpApplication() = default;

void
IncrementalUdpApplication::SetRemote(const Address& peer)
{
    m_peer = peer;
}

void
IncrementalUdpApplication::SetPacketSize(uint32_t pktSize)
{
    m_pktSize = pktSize;
}

void
IncrementalUdpApplication::AddBytes(uint64_t bytes)
{
    if (bytes == 0)
    {
        return;
    }

    m_pendingBytes += bytes;
    if (m_running)
    {
        ScheduleSend();
    }
}

uint64_t
IncrementalUdpApplication::GetPendingBytes() const
{
    return m_pendingBytes;
}

uint64_t
IncrementalUdpApplication::GetTotalSentBytes() const
{
    return m_totalSentBytes;
}

void
IncrementalUdpApplication::DoDispose()
{
    CancelSendEvent();
    m_socket = nullptr;
    m_unsentPacket = nullptr;
    Application::DoDispose();
}

void
IncrementalUdpApplication::StartApplication()
{
    NS_ABORT_MSG_IF(m_peer.IsInvalid(), "IncrementalUdpApplication requires a remote address");

    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
        const int ret = m_socket->Bind();
        if (ret == -1)
        {
            NS_FATAL_ERROR("IncrementalUdpApplication failed to bind UDP socket");
        }
        m_socket->Connect(m_peer);
        m_socket->SetAllowBroadcast(true);
        m_socket->ShutdownRecv();
        m_socket->SetSendCallback(MakeCallback(&IncrementalUdpApplication::HandleSend, this));
    }

    m_running = true;
    ScheduleSend();
}

void
IncrementalUdpApplication::StopApplication()
{
    m_running = false;
    CancelSendEvent();
    if (m_socket)
    {
        m_socket->Close();
    }
}

void
IncrementalUdpApplication::ScheduleSend()
{
    if (!m_running || !m_socket || !m_sendEvent.IsExpired())
    {
        return;
    }

    if (m_pendingBytes == 0 && !m_unsentPacket)
    {
        return;
    }

    m_sendEvent = Simulator::ScheduleNow(&IncrementalUdpApplication::TrySend, this);
}

void
IncrementalUdpApplication::TrySend()
{
    if (!m_running || !m_socket)
    {
        return;
    }

    while (m_unsentPacket || m_pendingBytes > 0)
    {
        Ptr<Packet> packet = m_unsentPacket;
        uint32_t intendedBytes = 0;
        if (!packet)
        {
            intendedBytes = static_cast<uint32_t>(std::min<uint64_t>(m_pktSize, m_pendingBytes));
            packet = Create<Packet>(intendedBytes);
        }
        else
        {
            intendedBytes = packet->GetSize();
        }

        const int actual = m_socket->Send(packet);
        if (actual == -1)
        {
            m_unsentPacket = packet;
            return;
        }
        if (actual == 0)
        {
            m_unsentPacket = packet;
            return;
        }
        if (actual > static_cast<int>(intendedBytes))
        {
            NS_FATAL_ERROR("IncrementalUdpApplication socket sent more bytes than requested");
        }

        m_totalSentBytes += static_cast<uint32_t>(actual);
        m_pendingBytes -= static_cast<uint32_t>(actual);
        if (actual == static_cast<int>(intendedBytes))
        {
            m_unsentPacket = nullptr;
            continue;
        }

        m_unsentPacket = packet->CreateFragment(actual, intendedBytes - static_cast<uint32_t>(actual));
        return;
    }
}

void
IncrementalUdpApplication::HandleSend(Ptr<Socket> socket, uint32_t)
{
    if (socket != m_socket || !m_running)
    {
        return;
    }
    ScheduleSend();
}

void
IncrementalUdpApplication::CancelSendEvent()
{
    if (!m_sendEvent.IsExpired())
    {
        Simulator::Cancel(m_sendEvent);
    }
}

} // namespace hb

} // namespace ns3
