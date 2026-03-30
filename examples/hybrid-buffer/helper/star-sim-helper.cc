#include "star-sim-helper.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("StarSimHelper");

StarSimHelper::StarSimHelper(std::string simName, Time start, Time stop)
    : StarSimBase(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
    Initialize();
}

StarSimHelper::~StarSimHelper()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelper::ConfigTraffic(uint64_t flowSize)
{
    NS_LOG_FUNCTION(this << flowSize);
    m_flowSize = flowSize;
}

void
StarSimHelper::SetupRouterPacketFilterDefault()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        // root classify rule: All flows goto hp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                    Ipv4Address::GetAny(),
                                    Ipv4Address::GetAny(),
                                    Ipv4Mask::GetZero(),
                                    Ipv4Mask::GetZero(),
                                    0,
                                    0xffff,
                                    0,
                                    0xffff,
                                    7);
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

void
StarSimHelper::SetupRouterPacketFilter8COS()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t dport = 0; dport <= 65535; dport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetZero(),
                                        Ipv4Address::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        dport,
                                        dport,
                                        dport % 8);
        }
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

void
StarSimHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterDefault();
}

void
StarSimHelper::SetupDefaultTraffic()
{
    NS_LOG_FUNCTION(this);
    // The first m_nReceivers nodes are receivers and the others are senders
    for (uint32_t sendid = 0; sendid < m_nHost; sendid++)
    {
        uint32_t recvid = (sendid + 1) % m_nHost;
        AddFlow(sendid, recvid, m_startTime, m_stopTime, 0, m_flowSize);
    }
}

void
StarSimHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);
    // if (m_flows.size() == 0) // Set up default flow when no flow is added
    // {
    //     SetupDefaultTraffic();
    // }

    for (auto& flow : m_flows)
    {
        NS_LOG_LOGIC(flow);

        NS_ASSERT_MSG(flow.rate <= m_routerRecvLinkCapacity, "Flow rate exceeds device capacity");

        std::cout << "flow rate: " << flow.rate << std::endl;

        uint16_t listenPort = m_listenPorts[flow.dstId];
        m_listenPorts[flow.dstId]++;
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        ApplicationContainer sinkApp;

        AddressValue recvAddress(
            InetSocketAddress(m_hostInterfaces.GetAddress(flow.dstId), listenPort));
        ApplicationContainer sourceApp;
        if (m_socketType == "tcp")
        {
            std::cout << "socket is tcp" << std::endl;
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_host.Get(flow.dstId));
            uint32_t payload = flow.pktSize ? flow.pktSize : GetPayloadSize(m_socketType);
            std::cout << "payload size: " << payload << std::endl;

            BulkSendHelper tcpSendHelper("ns3::TcpSocketFactory", Address());
            tcpSendHelper.SetAttribute("Remote", recvAddress);
            tcpSendHelper.SetAttribute("SendSize", UintegerValue(payload));
            tcpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            sourceApp = tcpSendHelper.Install(m_host.Get(flow.srcId));
        }
        else
        {
            std::cout << "socket is udp" << std::endl;
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_host.Get(flow.dstId));
            int32_t payload = flow.pktSize ? flow.pktSize : GetPayloadSize(m_socketType);
            std::cout << "payload size: " << payload << std::endl;

            OnOffHelper udpSendHelper("ns3::UdpSocketFactory", Address());
            udpSendHelper.SetAttribute("Remote", recvAddress);
            udpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            udpSendHelper.SetConstantRate(ConvertPhyRateToAppRate(flow.rate), payload);
            udpSendHelper.SetAttribute("OnTime", StringValue(flow.onTime));
            udpSendHelper.SetAttribute("OffTime", StringValue(flow.offTime));
            sourceApp = udpSendHelper.Install(m_host.Get(flow.srcId));
        }

        sinkApp.Start(m_startTime);
        sinkApp.Stop(m_stopTime);
        sourceApp.Start(flow.startTime);
        sourceApp.Stop(flow.stopTime);
        m_sinkApps.push_back(sinkApp);
        m_sourceApps.push_back(sourceApp);
    }
}

} // namespace hb

} // namespace ns3
