#include "sim-helper.h"

#include <ctime>

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("SimHelper");

void
SimHelper::FlowInfo::Print(std::ostream& os) const
{
    os << srcId << "->" << dstId << ", from " << startTime.GetSeconds() << "s to "
       << stopTime.GetSeconds() << "s, rate=" << rate.GetBitRate() / 1000.0 / 1000.0 / 1000.0
       << "Gbps, flowsize=" << size / 1024.0 / 1024.0 << "MB";
}

void
SimHelper::TraceFlows()
{
    NS_LOG_FUNCTION(this);
    std::cout << "Enable Flow Monitor." << std::endl;
    m_flowMonitorHelper.InstallAll();
}

SimHelper::SimHelper(std::string simName, Time start, Time stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_startTime = start;
    m_stopTime = stop;
    m_simName = simName;

    m_mtu_bytes = DEFAULT_MTU_BYTES;
    m_ip_header_bytes = DEFAULT_IPHDR_BYTES;
    m_tcp_header_bytes = DEFAULT_TCPHDR_BYTES;
}

SimHelper::~SimHelper()
{
    NS_LOG_FUNCTION(this);
}

DataRate
SimHelper::ConvertPhyRateToAppRate(DataRate phyRate, std::string socketType)
{
    NS_LOG_FUNCTION(phyRate << socketType);
    double payload = 0;
    double mtu = m_mtu_bytes;
    payload = GetPayloadSize(socketType);
    DataRate appRate = phyRate * (payload / mtu);
    return appRate;
}

DataRate
SimHelper::ConvertPhyRateToAppRate(DataRate phyRate)
{
    NS_LOG_FUNCTION(this << phyRate);
    return ConvertPhyRateToAppRate(phyRate, m_socketType);
}

void 
SimHelper::SetMTU(uint32_t byte)
{
    NS_LOG_FUNCTION(this);
    m_mtu_bytes = byte;
}
    
void 
SimHelper::SetTCPHeaderBytes(uint32_t byte)
{
    NS_LOG_FUNCTION(this);
    m_tcp_header_bytes = byte;
}
    
void 
SimHelper::SetIPHeaderBytes(uint32_t byte)
{
    NS_LOG_FUNCTION(this);
    m_ip_header_bytes = byte;
}

void
SimHelper::Initialize()
{
    NS_LOG_FUNCTION(this);
    ConfigTopology();
    ConfigTransport();
    ConfigRoute();
    ConfigTraffic();
}

void
SimHelper::ConfigTransport(std::string socketType, std::string ccType)
{
    NS_LOG_FUNCTION(this << socketType << ccType);
    if (socketType == "tcp" || socketType == "udp")
    {
        m_socketType = socketType;
    }
    else
    {
        std::cerr << "unsupport socket type (supported: tcp, udp): " << socketType << std::endl;
    }

    m_ccType = ccType;

    Config::SetDefault("ns3::TcpL4Protocol::SocketType", StringValue(ccType));
    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(DEFAULT_TCPPAYLOAD_BYTES));
    // Disable Delayed ACK
    Config::SetDefault("ns3::TcpSocket::DelAckCount", UintegerValue(0));
    // Disable Nagle's algorithm
    Config::SetDefault("ns3::TcpSocket::TcpNoDelay", BooleanValue(true));
    // TCP RTO timeout when opening connection
    Config::SetDefault("ns3::TcpSocket::ConnTimeout", TimeValue(MilliSeconds(5)));
    Config::SetDefault("ns3::TcpSocketBase::MinRto", TimeValue(MilliSeconds(5)));
    Config::SetDefault("ns3::TcpSocket::InitialCwnd", UintegerValue(10));
    // Clock Granularity used in RTO calculations
    Config::SetDefault("ns3::TcpSocketBase::ClockGranularity", TimeValue(MicroSeconds(1)));
    Config::SetDefault("ns3::TcpSocketState::MaxPacingRate", StringValue("400Gbps"));
    // Config::SetDefault("ns3::RttEstimator::InitialEstimation", TimeValue(MicroSeconds(100)));
    Config::SetDefault("ns3::TcpSocket::SndBufSize", UintegerValue(GetMaxCwnd()));
    Config::SetDefault("ns3::TcpSocket::RcvBufSize", UintegerValue(160L << 20));
}

void
SimHelper::PopulateRoutingTables()
{
    NS_LOG_FUNCTION(this);
    // setup ip routing tables to get total ip-level connectivity.
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();
}

void
SimHelper::SetupTracing()
{
    NS_LOG_FUNCTION(this);
    Config::SetDefault("ns3::PcapFileWrapper::NanosecMode", BooleanValue(true));
    TraceTrafficManager();
    TraceOffChipBuffer();
    TraceOnChipBuffer();
    TracePort();
    TraceFlows();
}

void
SimHelper::Setup()
{
    NS_LOG_FUNCTION(this);
    SetupSimulator();
    CreateTopology();
    PopulateRoutingTables();
    SetupHostQueueDisc();
    SetupRouterQueueDisc();
    SetupRouterPacketFilter();
    SetupSwitch();
    AttachMemorySystem();
    CreateTraffic();
    SetupTracing();
}

void
SimHelper::Run()
{
    NS_LOG_FUNCTION(this);
    std::cout << "Setup" << std::endl;
    Setup();
    Simulator::Stop(m_stopTime);
    std::cout << "Run Simulation." << std::endl;
    time_t start = time(nullptr);
    Simulator::Run();
    time_t end = time(nullptr);
    std::cout << "Simulation Done" << std::endl;
    std::cout << "Real time: " << end - start << "s, " << (end - start) / 60 << "min" << std::endl;
    Finish();
    Simulator::Destroy();
}

void
SimHelper::Finish()
{
    NS_LOG_FUNCTION(this);
    
    std::stringstream flowMonitorFname;
    flowMonitorFname << "flow-monitor-" << m_simName << ".xml";
    std::cout << "Simulation Done, Genrate FlowResult: " << flowMonitorFname.str() << std::endl;
    m_flowMonitorHelper.GetMonitor()->SerializeToXmlFile(flowMonitorFname.str(), false, false);
}

} // namespace hb

} // namespace ns3
