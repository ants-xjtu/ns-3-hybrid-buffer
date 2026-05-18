#include "qbb-point-to-point-helper.h"

#include "ns3/broadcom-egress-queue.h"
#include "ns3/mac48-address.h"
#include "ns3/net-device-queue-interface.h"
#include "ns3/point-to-point-net-device.h"
#include "ns3/qbb-channel.h"
#include "ns3/qbb-net-device.h"
#include "ns3/queue.h"

namespace ns3
{

QbbPointToPointHelper::QbbPointToPointHelper()
{
    m_queueFactory.SetTypeId("ns3::DropTailQueue<Packet>");
    m_qbbDeviceFactory.SetTypeId("ns3::QbbNetDevice");
    m_p2pDeviceFactory.SetTypeId("ns3::PointToPointNetDevice");
    m_channelFactory.SetTypeId("ns3::QbbChannel");
}

void
QbbPointToPointHelper::SetQueue(std::string type,
                                std::string n1,
                                const AttributeValue& v1,
                                std::string n2,
                                const AttributeValue& v2,
                                std::string n3,
                                const AttributeValue& v3,
                                std::string n4,
                                const AttributeValue& v4)
{
    m_queueFactory.SetTypeId(type);
    if (!n1.empty())
    {
        m_queueFactory.Set(n1, v1);
    }
    if (!n2.empty())
    {
        m_queueFactory.Set(n2, v2);
    }
    if (!n3.empty())
    {
        m_queueFactory.Set(n3, v3);
    }
    if (!n4.empty())
    {
        m_queueFactory.Set(n4, v4);
    }
}

void
QbbPointToPointHelper::SetQbbDeviceAttribute(std::string n1, const AttributeValue& v1)
{
    m_qbbDeviceFactory.Set(n1, v1);
}

void
QbbPointToPointHelper::SetPointToPointDeviceAttribute(std::string n1, const AttributeValue& v1)
{
    m_p2pDeviceFactory.Set(n1, v1);
}

void
QbbPointToPointHelper::SetChannelAttribute(std::string n1, const AttributeValue& v1)
{
    m_channelFactory.Set(n1, v1);
}

NetDeviceContainer
QbbPointToPointHelper::Install(Ptr<Node> switchNode, Ptr<Node> hostNode)
{
    NetDeviceContainer container;

    Ptr<PointToPointNetDevice> switchDev = m_p2pDeviceFactory.Create<PointToPointNetDevice>();
    switchDev->SetAddress(Mac48Address::Allocate());
    switchNode->AddDevice(switchDev);
    Ptr<Queue<Packet>> switchQueue = m_queueFactory.Create<Queue<Packet>>();
    switchDev->SetQueue(switchQueue);
    // The switch-facing edge port uses a standard PointToPointNetDevice queue,
    // so wire it into NDQI to let qdisc observe stop/wake events.
    Ptr<NetDeviceQueueInterface> switchNdqi = CreateObject<NetDeviceQueueInterface>();
    switchNdqi->GetTxQueue(0)->ConnectQueueTraces(switchQueue);
    switchDev->AggregateObject(switchNdqi);

    Ptr<QbbNetDevice> hostDev = m_qbbDeviceFactory.Create<QbbNetDevice>();
    hostDev->SetAddress(Mac48Address::Allocate());
    hostNode->AddDevice(hostDev);
    hostDev->SetQueue(CreateObject<BEgressQueue>());

    Ptr<QbbChannel> channel = m_channelFactory.Create<QbbChannel>();
    switchDev->Attach(channel);
    hostDev->Attach(channel);

    container.Add(switchDev);
    container.Add(hostDev);
    return container;
}

} // namespace ns3
