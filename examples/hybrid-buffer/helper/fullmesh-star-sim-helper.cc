#include "fullmesh-star-sim-helper.h"

#include "../applications/fullmesh-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("FullmeshStarSimHelper");

FullmeshStarSimHelper::FullmeshStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
    m_pktSize = 0;
    m_setSender = false;
    m_setStartTime = false;
    m_sqNum = 1;
    m_enableExitOnDrop = false;
    m_dropCheckStartTime = start;
    m_is8Cos = false;
}

FullmeshStarSimHelper::~FullmeshStarSimHelper()
{
    NS_LOG_FUNCTION(this);
}

void
FullmeshStarSimHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);

    FullmeshHelper fullmeshHelper("ns3::UdpSocketFactory");
    if (m_socketType == "tcp")
    {
        fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::TcpSocketFactory"));
        if (m_pktSize) {
            uint32_t protoSize = PPPHDR_BYTES + IPHDR_BYTES + TCPHDR_BYTES;
            uint32_t sendSize = m_pktSize > protoSize ? m_pktSize-protoSize : m_pktSize;
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(sendSize));
        } else {
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
        }
    }
    else
    {
        fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::UdpSocketFactory"));
        if (m_pktSize) {
            uint32_t protoSize = PPPHDR_BYTES + IPHDR_BYTES + UDPHDR_BYTES;
            uint32_t sendSize = m_pktSize > protoSize ? m_pktSize-protoSize : m_pktSize;
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(sendSize));
        } else {
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(UDPPAYLOAD_BYTES));
        }
    }
    fullmeshHelper.SetAttribute("MaxBytes", UintegerValue(0));

    for (uint32_t i = 0; i < m_fullmeshSocket.size(); i++)
    {
        std::vector<int> &recvGroup = m_fullmeshSocket[i];
        std::vector<int> &weightGroup = m_fullmeshWeight[i];
        std::vector<int> sendGroup;
        if (m_setSender) {
            sendGroup = m_fullmeshSender[i];
        }
        else {
            for (int recvId : recvGroup) sendGroup.push_back(recvId + m_nReceivers);
        }

        // Start 8 listen ports on each recv host
        std::vector<std::vector<Address>> recvAddresses(recvGroup.size());
        for (uint32_t j = 0; j < recvGroup.size(); j++) {
            int recvId = recvGroup[j];
            uint16_t listenPortBase = 1000;
            for (uint16_t listenPort = listenPortBase; listenPort < listenPortBase+8; listenPort++)
            {
                Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
                Address sinkAddress(InetSocketAddress(m_spokeInterfaces.GetAddress(recvId), listenPort));

                ApplicationContainer sinkApp;
                if (m_socketType == "tcp")
                {
                    PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
                    sinkApp = sinkHelper.Install(m_spokes.Get(recvId));
                }
                else
                {
                    PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
                    sinkApp = sinkHelper.Install(m_spokes.Get(recvId));
                }
                sinkApp.Start(m_startTime);
                sinkApp.Stop(m_stopTime);
                m_sinkApps.push_back(sinkApp);

                recvAddresses[j].push_back(sinkAddress);
            }
        }

        // Start fullmesh app on each send host
        for (uint32_t j = 0; j < sendGroup.size(); j++) {
            int sendId = sendGroup[j];
            ApplicationContainer sourceApp = fullmeshHelper.Install(m_spokes.Get(sendId));
            Ptr<FullmeshApplication> fullmeshApp = DynamicCast<FullmeshApplication>(sourceApp.Get(0));

            if (m_setStartTime) {
                sourceApp.Start(m_fullmeshStartTime[i][j]);
            }
            else {
                sourceApp.Start(m_startTime);
            }
            sourceApp.Stop(m_stopTime);
            m_sourceApps.push_back(sourceApp);
                
            for (uint32_t recvCnt = 0; recvCnt < recvAddresses.size(); recvCnt++) {
                for (uint32_t sqCnt = 0; sqCnt < m_sqNum; sqCnt++) {
                    if (m_is8Cos) {
                        for (uint32_t addrCnt = 0; addrCnt < 8; addrCnt++) {
                            fullmeshApp->AddRemote(recvAddresses[recvCnt][addrCnt], weightGroup[recvCnt]);
                        }
                    }
                    else {
                        fullmeshApp->AddRemote(recvAddresses[recvCnt][0], weightGroup[recvCnt]);
                    }
                }
            }
        }
    }

    // normal flow.
    uint16_t baseListenPort = 1000;

    for (auto& flow : m_flows)
    {
        NS_LOG_LOGIC(flow);
        uint16_t listenPort = baseListenPort + m_spokes.Get(flow.dstId)->GetNApplications();
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        ApplicationContainer sinkApp;

        AddressValue recvAddress(
            InetSocketAddress(m_spokeInterfaces.GetAddress(flow.dstId), listenPort));
        ApplicationContainer sourceApp;
        if (m_socketType == "tcp")
        {
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(flow.dstId));
            uint32_t payload = flow.pktSize ? flow.pktSize : TCPPAYLOAD_BYTES;

            BulkSendHelper tcpSendHelper("ns3::TcpSocketFactory", Address());
            tcpSendHelper.SetAttribute("Remote", recvAddress);
            tcpSendHelper.SetAttribute("SendSize", UintegerValue(payload));
            tcpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            sourceApp = tcpSendHelper.Install(m_spokes.Get(flow.srcId));
        }
        else
        {
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(flow.dstId));
            int32_t payload = flow.pktSize ? flow.pktSize : UDPPAYLOAD_BYTES;

            OnOffHelper udpSendHelper("ns3::UdpSocketFactory", Address());
            udpSendHelper.SetAttribute("Remote", recvAddress);
            udpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            udpSendHelper.SetConstantRate(ConvertPhyRateToAppRate(flow.rate), payload);
            udpSendHelper.SetAttribute("OnTime", StringValue(flow.onTime));
            udpSendHelper.SetAttribute("OffTime", StringValue(flow.offTime));
            sourceApp = udpSendHelper.Install(m_spokes.Get(flow.srcId));
        }

        sinkApp.Start(flow.startTime);
        sinkApp.Stop(flow.stopTime);
        sourceApp.Start(flow.startTime);
        sourceApp.Stop(flow.stopTime);
        m_sinkApps.push_back(sinkApp);
        m_sourceApps.push_back(sourceApp);
    }
}

void
FullmeshStarSimHelper::TraceMmu()
{
    NS_LOG_FUNCTION(this);
    StarSimHelper::TraceMmu();

    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();

    if (m_enableExitOnDrop)
    {
        mmu->TraceConnectWithoutContext(
            "CheckAdmission", MakeCallback(&FullmeshStarSimHelper::CheckQueueDrop, this));
    }
}

void
FullmeshStarSimHelper::SetUpFullMeshTraffic(std::vector<std::vector<int>>* fullmeshSocket, std::vector<std::vector<int>>* fullmeshWeight)
{
    NS_LOG_FUNCTION(this);

    // The fullmesh can be within some port group.
    // so use a Two-dimensional array to represent fullmesh port group.
    m_fullmeshSocket = (*fullmeshSocket);
    m_fullmeshWeight = (*fullmeshWeight);
}

void
FullmeshStarSimHelper::SetUpFullMeshStartTime(std::vector<std::vector<Time>>* fullmeshStartTime)
{
    NS_LOG_FUNCTION(this);
    m_fullmeshStartTime = (*fullmeshStartTime);
    m_setStartTime = true;
}

void
FullmeshStarSimHelper::SetUpFullMeshSender(std::vector<std::vector<int>>* fullmeshSender)
{
    NS_LOG_FUNCTION(this);
    m_fullmeshSender = (*fullmeshSender);
    m_setSender = true;
}

void
FullmeshStarSimHelper::SetSqNum(uint32_t sqNum)
{
    NS_LOG_FUNCTION(this);
    m_sqNum = sqNum;
}

void
FullmeshStarSimHelper::SetPktSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);

    m_pktSize = size;
    Config::SetDefault("ns3::PointToPointNetDevice::Mtu", UintegerValue(m_pktSize));
}

void
FullmeshStarSimHelper::EnableExitOnDrop()
{
    NS_LOG_FUNCTION(this);
    m_enableExitOnDrop = true;
}

void
FullmeshStarSimHelper::AddQueueToCheckDrop(uint32_t port, uint32_t pri, uint32_t queue)
{
    NS_LOG_FUNCTION(this << port << pri << queue);
    std::string queueStr = std::to_string(port) + "-" + std::to_string(pri) + "-" + std::to_string(queue);
    m_dropCheckQueues.insert(queueStr);
}

void
FullmeshStarSimHelper::SetUpDropCheckStartTime(Time time)
{
    NS_LOG_FUNCTION(this << time);
    m_dropCheckStartTime = time;
}

void
FullmeshStarSimHelper::CheckQueueDrop(Ptr<const Packet> packet, uint32_t result)
{
    NS_LOG_FUNCTION(this << packet << result);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t pri = packet->GetMmuUsedPriority();
    uint32_t queue = packet->GetMmuUsedQueueId();
    std::string queueStr = std::to_string(port) + "-" + std::to_string(pri) + "-" + std::to_string(queue);
    Time now = Simulator::Now();
    if (now > m_dropCheckStartTime && result == 2 && m_dropCheckQueues.find(queueStr) != m_dropCheckQueues.end())
    {
        std::cout << now << " FullmeshStarSimHelper: queue "
            << queueStr << " dropped, exit simulator ..." << std::endl;
        exit(1);
    }
}

void
FullmeshStarSimHelper::Set8Cos()
{
    NS_LOG_FUNCTION(this);
    m_is8Cos = true;
}

} // namespace hb

} // namespace ns3
