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

    m_rvFlowInterval = nullptr;
    m_rvFlowSizeCdf = nullptr;

    Initialize();
}

StarSimCDFHelper::~StarSimCDFHelper()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimCDFHelper::ConfigTraffic(double load, std::string flowSizeCdfFile, Time duration) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_load = load;
    m_flowSizeCdfFile = flowSizeCdfFile;
    m_trafficDuration = duration;
    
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
StarSimCDFHelper::ConfigTraffic()
{
    NS_LOG_FUNCTION(this);
    ConfigTraffic(0.95, "examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(1));
}

void
StarSimCDFHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvFlowInterval == nullptr || m_rvFlowSizeCdf == nullptr)
    {
        NS_FATAL_ERROR("Flow interval and CDF random variables are not created yet");
    }

    std::cout << "Generate flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_trafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < m_spokes.GetN(); dstId++) 
    {      
        uint32_t port = 5000;
        Time timeFlowStart = Seconds(m_rvFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            uint32_t flowSize = m_rvFlowSizeCdf->GetInteger();
            totalFlowSize += flowSize;
            do
            {
                srcId = rand() % m_spokes.GetN();
            } 
            while (srcId == dstId);
           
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
    
            timeFlowStart += Seconds(m_rvFlowInterval->GetValue());
            port++;
            nFlows++;
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
StarSimCDFHelper::SetupRouterPacketFilterCS7()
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
StarSimCDFHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterCS7();
}


}//namespace hb

} // namespace ns3
