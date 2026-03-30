#include "star-sim-cdf-helper.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("StarSimCDFHelper");

StarSimCDFHelper::StarSimCDFHelper(std::string simName, Time start, Time stop)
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

StarSimCDFHelper::~StarSimCDFHelper()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimCDFHelper::ConfigNormalTraffic(double load, std::string flowSizeCdfFile, Time duration) 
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
StarSimCDFHelper::ConfigIncastTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders) 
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
StarSimCDFHelper::ConfigTraffic()
{
    NS_LOG_FUNCTION(this);
    ConfigNormalTraffic(0.5, "examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(1));
    ConfigIncastTraffic(0.8, "examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(1), 8);
}

void
StarSimCDFHelper::CreateTraffic()
{
    CreateNormalCDFTraffic();
    CreateIncastCDFTraffic();
}

void
StarSimCDFHelper::CreateNormalCDFTraffic()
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

    for (; dstId < m_nHost; dstId++) 
    {
        uint32_t port = NORMALCDFSTARTPORT;
        Time timeFlowStart = Seconds(m_rvNormalFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            uint32_t flowSize = m_rvNormalFlowSizeCdf->GetInteger();
            totalFlowSize += flowSize;
            do
            {
                srcId = rand() % m_nHost;
            } while (srcId == dstId);
           
            std::cout << "server " << srcId << " send to server " << dstId << 
            " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";  
 
            InetSocketAddress remoteAddress(m_hostInterfaces.GetAddress(dstId), port);
            BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
            sendHelper.SetAttribute("SendSize", UintegerValue(GetPayloadSize("tcp")));
            sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
            sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
            sendHelper.Install(m_host.Get(srcId));
            
            PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                        InetSocketAddress(Ipv4Address::GetAny(), port));
            recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
            recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
            recvHelper.Install(m_host.Get(dstId));
    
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
StarSimCDFHelper::CreateIncastCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvBurstFlowSizeCdf == nullptr || m_rvBurstFlowInterval == nullptr || m_burstLoad == 0)
    {
        std::cout << "Burst interval and CDF random variables are not created yet" << std::endl;
        return;
    }

    if (m_cdfBurstSender >= m_nHost)
    {
        std::cout << "The burst sender is not legal, we set it to be m_nspokes." << std::endl;
        m_cdfBurstSender = m_nHost - 1;
    }

    std::cout << "Generate Burst flows." << std::endl;
    std::cout << "load: " << m_burstLoad << " cdf File: " << m_flowSizeBurstCdfFile << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_burstTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;
    for (; dstId < m_nHost; dstId++) 
    {
        uint32_t port = BURSTCDFSTARTPORT;
        Time timeFlowStart = Seconds(m_rvBurstFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            std::vector<uint32_t> burstSenders(m_nHost, 0);
            for (uint32_t i = 0; i < m_cdfBurstSender; i++)
            {
                uint32_t flowSize = m_rvBurstFlowSizeCdf->GetInteger();
                totalFlowSize += flowSize;
                do
                {
                    srcId = rand() % m_nHost;
                } while (srcId == dstId || burstSenders[srcId] == 1);

                burstSenders[srcId] = 1;
            
                std::cout << "server " << srcId << " send to server " << dstId << " in dst port: " << port
                << " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";  
    
                InetSocketAddress remoteAddress(m_hostInterfaces.GetAddress(dstId), port);
                BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
                sendHelper.SetAttribute("SendSize", UintegerValue(GetPayloadSize("tcp")));
                sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
                sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
                sendHelper.Install(m_host.Get(srcId));
                
                PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                            InetSocketAddress(Ipv4Address::GetAny(), port));
                recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
                recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
                recvHelper.Install(m_host.Get(dstId));
        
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
StarSimCDFHelper::SetupRouterPacketFilterDefault()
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
                                    2);
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

void
StarSimCDFHelper::SetupRouterPacketFilter8COS()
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
StarSimCDFHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterDefault();
}

}//namespace hb

} // namespace ns3
