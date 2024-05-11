#include "star-sim-cdf-symmetric-helper.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("StarSimCDFSymmetricHelper");

StarSimCDFSymmetricHelper::StarSimCDFSymmetricHelper(std::string simName, Time start, Time stop)
    : StarSimBase(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_rvNormalFlowSizeCdf = nullptr;
    m_rvNormalFlowInterval = nullptr;
    m_rvBurstFlowSizeCdf = nullptr;
    m_rvBurstFlowInterval = nullptr;

    m_normalLoad = 0;
    m_burstLoad = 0;

    Initialize();
}

StarSimCDFSymmetricHelper::~StarSimCDFSymmetricHelper()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimCDFSymmetricHelper::ConfigNormalTraffic(double load, std::string flowSizeCdfFile, Time duration) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_normalLoad = load;
    m_flowSizeNormalCdfFile = flowSizeCdfFile;
    m_normalTrafficDuration = duration;
    
    if (!m_normalFlowSizeCdf.LoadCdf(m_flowSizeNormalCdfFile))
    {
        NS_FATAL_ERROR("Error when loading CDF file");
        return;
    }
    
    m_rvNormalFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvNormalFlowSizeCdf = m_normalFlowSizeCdf.CreateEmpiricalRv();
    m_rvNormalFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_normalFlowSizeCdf, m_normalLoad)));
}

void
StarSimCDFSymmetricHelper::ConfigBurstTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_burstLoad = load / burstSenders;
    m_flowSizeBurstCdfFile = flowSizeCdfFile;
    m_burstTrafficDuration = duration;
    m_cdfBurstSender = burstSenders;
    
    if (!m_burstFlowSizeCdf.LoadCdf(m_flowSizeBurstCdfFile))
    {
        NS_FATAL_ERROR("Error when loading CDF file");
        return;
    }
    
    m_rvBurstFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvBurstFlowSizeCdf = m_burstFlowSizeCdf.CreateEmpiricalRv();
    m_rvBurstFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_burstFlowSizeCdf, m_burstLoad)));
}

// default set.
void
StarSimCDFSymmetricHelper::ConfigTraffic()
{
}

void
StarSimCDFSymmetricHelper::CreateNormalTraffic()
{
    NS_LOG_FUNCTION(this);
    uint16_t baseListenPort = 1000;
    if (m_flows.size() == 0) // Set up default flow when no flow is added
    {
        return;
    }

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
StarSimCDFSymmetricHelper::CreateTraffic()
{
    CreateNormalCDFTraffic();
    CreateBurstCDFTraffic();
    CreateNormalTraffic();
}

void
StarSimCDFSymmetricHelper::CreateNormalCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvNormalFlowInterval == nullptr || m_rvNormalFlowSizeCdf == nullptr || m_normalLoad == 0)
    {
        NS_LOG_INFO("Flow interval and CDF random variables are not created yet");
        return;
    }

    std::cout << "Generate Normal flows." << std::endl;
    std::cout << "load: " << m_normalLoad << " cdf File: " << m_flowSizeNormalCdfFile << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_normalTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < m_nSpokes; dstId++) 
    {
        uint32_t port = NORMALCDFSTARTPORT;
        Time timeFlowStart = Seconds(m_rvNormalFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            uint32_t flowSize = m_rvNormalFlowSizeCdf->GetInteger();
            totalFlowSize += flowSize;
            do
            {
                srcId = rand() % m_nSpokes;
            } while (srcId == dstId);
           
            std::cout << "server " << srcId << " send to server " << dstId << 
            " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";  
 
            InetSocketAddress remoteAddress(m_spokeInterfaces.GetAddress(dstId), port);
            BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
            sendHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
            sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
            sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
            sendHelper.Install(m_spokes.Get(srcId));
            
            PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                        InetSocketAddress(Ipv4Address::GetAny(), port));
            recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
            recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
            recvHelper.Install(m_spokes.Get(dstId));
    
            timeFlowStart += Seconds(m_rvNormalFlowInterval->GetValue());
            port++;
            if (port >= BURSTCDFSTARTPORT)
            {
                port = NORMALCDFSTARTPORT;
            }
            nFlows++;
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
StarSimCDFSymmetricHelper::CreateBurstCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvBurstFlowSizeCdf == nullptr || m_rvBurstFlowInterval == nullptr || m_burstLoad == 0)
    {
        std::cout << "Burst interval and CDF random variables are not created yet" << std::endl;
        return;
    }

    if (m_cdfBurstSender > m_nSpokes)
    {
        std::cout << "The burst sender is not legal, we set it to be m_nspokes." << std::endl;
        m_cdfBurstSender = m_nSpokes;
    }

    std::cout << "Generate Burst flows." << std::endl;
    std::cout << "load: " << m_burstLoad << " cdf File: " << m_flowSizeBurstCdfFile << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_burstTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;
    for (; dstId < m_nSpokes; dstId++) 
    {
        uint32_t port = BURSTCDFSTARTPORT;
        Time timeFlowStart = Seconds(m_rvBurstFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            std::vector<uint32_t> burstSenders(m_nSpokes, 0);
            for (uint32_t i = 0; i < m_cdfBurstSender; i++)
            {
                uint32_t flowSize = m_rvBurstFlowSizeCdf->GetInteger();
                totalFlowSize += flowSize;
                do
                {
                    srcId = rand() % m_nSpokes;
                } while (srcId == dstId || burstSenders[srcId] == 1);

                burstSenders[srcId] = 1;
            
                std::cout << "server " << srcId << " send to server " << dstId << " in dst port: " << port
                << " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";  
    
                InetSocketAddress remoteAddress(m_spokeInterfaces.GetAddress(dstId), port);
                BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
                sendHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
                sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
                sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
                sendHelper.Install(m_spokes.Get(srcId));
                
                PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                            InetSocketAddress(Ipv4Address::GetAny(), port));
                recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
                recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
                recvHelper.Install(m_spokes.Get(dstId));
        
                port++;
                if (port >= PORTEND) {
                    port = BURSTCDFSTARTPORT;
                }
                nFlows++;
            }
            timeFlowStart += Seconds(m_rvBurstFlowInterval->GetValue());
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
StarSimCDFSymmetricHelper::SetupRouterPacketFilterCS7()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule: All flows goto hp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        rootFilter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                    Ipv4Address::GetAny(),
                                    Ipv4Address::GetAny(),
                                    Ipv4Mask::GetZero(),
                                    Ipv4Mask::GetZero(),
                                    0,
                                    0xffff,
                                    0,
                                    0xffff,
                                    0);
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 classify rule: all flows go to queue 0
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            l2Filter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                      Ipv4Address::GetAny(),
                                      Ipv4Address::GetAny(),
                                      Ipv4Mask::GetZero(),
                                      Ipv4Mask::GetZero(),
                                      0,
                                      0xffff,
                                      0,
                                      0xffff,
                                      0);
            l2Qdisc->AddPacketFilter(l2Filter);
        }
    }
}

void
StarSimCDFSymmetricHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterCS7();
}


}//namespace hb

} // namespace ns3
