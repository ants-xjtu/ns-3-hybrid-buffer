#include "star-sim-cdf-asymmetric-helper.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("StarSimCDFAsymmetricHelper");

StarSimCDFAsymmetricHelper::StarSimCDFAsymmetricHelper(std::string simName, Time start, Time stop)
    : StarSimBase(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_rvFlowInterval = nullptr;
    m_rvFlowSizeCdf = nullptr;
    m_cdfReceivers = 0;
    m_cdfStartTime = Time(0);

    Initialize();
}

StarSimCDFAsymmetricHelper::~StarSimCDFAsymmetricHelper()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimCDFAsymmetricHelper::ConfigTraffic(double load, std::string flowSizeCdfFile, Time duration, Time Off, uint32_t round) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_load = load;
    m_flowSizeCdfFile = flowSizeCdfFile;
    m_trafficDuration = duration;
    m_trafficOff = Off;
    m_onOffRound = round;
    
    if (!m_flowSizeCdf.LoadCdf(m_flowSizeCdfFile))
    {
        NS_FATAL_ERROR("Error when loading CDF file");
        return;
    }
    
    m_rvFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvFlowSizeCdf = m_flowSizeCdf.CreateEmpiricalRv();
    m_rvFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate()));
}

void
StarSimCDFAsymmetricHelper::ConfigTraffic(double load, std::string flowSizeCdfFile, Time duration)
{
    NS_LOG_FUNCTION(this);
    ConfigTraffic(0.95, "/home/ttang/switch/examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(1));
    ConfigTraffic(load, flowSizeCdfFile, duration, MicroSeconds(0), 1);
}

void
StarSimCDFAsymmetricHelper::ConfigTraffic()
{
    NS_LOG_FUNCTION(this);
    ConfigTraffic(0.95, "/home/slyang/Project/switch/examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(1), MilliSeconds(0), 1);
}

void
StarSimCDFAsymmetricHelper::CreateNormalTraffic()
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
StarSimCDFAsymmetricHelper::CreateTraffic()
{
    CreateCDFTraffic();
    // CreateNormalTraffic();
}

void
StarSimCDFAsymmetricHelper::ConfigCDFTraffic(uint32_t cdfReceivers, Time CdfStart)
{
    NS_LOG_FUNCTION(this);

    m_cdfReceivers = cdfReceivers;
    m_cdfStartTime = CdfStart;
}

void
StarSimCDFAsymmetricHelper::CreateCDFTraffic()
{
    NS_LOG_FUNCTION(this);
    uint32_t cdf_Recevier;

    if (m_rvFlowInterval == nullptr || m_rvFlowSizeCdf == nullptr)
    {
        NS_FATAL_ERROR("Flow interval and CDF random variables are not created yet");
    }

    std::cout << "Generate flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time startTime;
    if (m_cdfStartTime != Time(0)) {
        startTime = m_cdfStartTime;
    } else {
        startTime = m_startTime;
    }

    Time timeFlowLaunchEnd = startTime + (m_trafficDuration + m_trafficOff) * m_onOffRound;
    Time timeFlowEnd;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    if (m_cdfReceivers)
    {
        cdf_Recevier = m_cdfReceivers;
    }
    else
    {
        cdf_Recevier = m_nReceivers;
    }

    for (; startTime < timeFlowLaunchEnd; startTime += m_trafficOff)
    {
        timeFlowEnd = startTime + m_trafficDuration;
        for (; dstId < cdf_Recevier; dstId++) 
        {      
            uint32_t port = 5000;
            Time timeFlowStart = Seconds(m_rvFlowInterval->GetValue());
            while (timeFlowStart < timeFlowEnd) 
            {
                uint32_t flowSize = m_rvFlowSizeCdf->GetInteger();
                totalFlowSize += flowSize;
                srcId = rand() % (cdf_Recevier);
            
                std::cout << "server " << srcId + m_nReceivers << " send to server " << dstId << 
                " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";  
    
                InetSocketAddress remoteAddress(m_spokeInterfaces.GetAddress(dstId), port);
                BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
                sendHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
                sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
                sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
                sendHelper.Install(m_spokes.Get(srcId + m_nReceivers));
                
                PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                            InetSocketAddress(Ipv4Address::GetAny(), port));
                recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
                recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
                recvHelper.Install(m_spokes.Get(dstId));
        
                timeFlowStart += Seconds(m_rvFlowInterval->GetValue());
                port++;
                nFlows++;
            }
        }
        startTime = timeFlowEnd + m_trafficOff;
    }


    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
StarSimCDFAsymmetricHelper::SetupRouterPacketFilterCS7()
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
StarSimCDFAsymmetricHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterCS7();
}


}//namespace hb

} // namespace ns3
