#include "sim-helper.h"

#include "ns3/system-path.h"

#include <ctime>

namespace ns3
{

namespace hb
{

namespace
{

bool
StartsWith(const std::string& value, const std::string& prefix)
{
    return value.rfind(prefix, 0) == 0;
}

std::string
ResolveTraceSubdir(const std::string& filename)
{
    if (StartsWith(filename, "sram-") || StartsWith(filename, "queue-sram-"))
    {
        return "sram";
    }
    if (StartsWith(filename, "wbuffer-") || StartsWith(filename, "wcache-") ||
        StartsWith(filename, "queue-wcache-"))
    {
        return "wbuffer";
    }
    if (StartsWith(filename, "hbm-") || StartsWith(filename, "queue-hbm-"))
    {
        return "hbm";
    }
    if (StartsWith(filename, "dram-"))
    {
        return "dram";
    }
    if (StartsWith(filename, "port-throughput-"))
    {
        return "port";
    }
    if (StartsWith(filename, "mmu-stats-"))
    {
        return "mmu";
    }
    if (StartsWith(filename, "rdma-fct-"))
    {
        return "rdma";
    }
    if (StartsWith(filename, "flow-monitor-"))
    {
        return "flow-monitor";
    }
    if (StartsWith(filename, "bm-result-") || StartsWith(filename, "voq-stats-") ||
        StartsWith(filename, "packet-admin-") || StartsWith(filename, "packet-read-latency-") ||
        StartsWith(filename, "sq-throughput-") || StartsWith(filename, "queue-throughput-") ||
        StartsWith(filename, "queue-usage-"))
    {
        return "stats";
    }
    return "";
}

} // namespace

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
    if (!m_enableFlowMonitor)
    {
        return;
    }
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
    m_enableFlowMonitor = true;
    m_progressInterval = TimeStep(0);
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
SimHelper::SetEnableFlowMonitor(bool enable)
{
    NS_LOG_FUNCTION(this << enable);
    m_enableFlowMonitor = enable;
}

void
SimHelper::SetOutputDir(const std::string& path)
{
    NS_LOG_FUNCTION(this << path);
    m_outputDir = path;
}

void
SimHelper::SetProgressInterval(Time interval)
{
    NS_LOG_FUNCTION(this << interval);
    m_progressInterval = interval;
}

std::string
SimHelper::ResolveOutputPath(const std::string& filename) const
{
    if (m_outputDir.empty())
    {
        return filename;
    }

    SystemPath::MakeDirectories(m_outputDir);

    const std::string subdir = ResolveTraceSubdir(filename);
    if (subdir.empty())
    {
        return SystemPath::Append(m_outputDir, filename);
    }

    const std::string traceDir = SystemPath::Append(m_outputDir, subdir);
    SystemPath::MakeDirectories(traceDir);
    return SystemPath::Append(traceDir, filename);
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
    if (m_progressInterval > TimeStep(0))
    {
        Simulator::Schedule(m_progressInterval, &PrintProgress, m_progressInterval);
    }
    Simulator::Stop(m_stopTime);
    std::cout << "Run Simulation." << std::endl;
    time_t start = time(nullptr);
    Simulator::Run();
    std::cout << "Simulation Done at sim time: " << Simulator::Now().GetMilliSeconds() << " ms"
              << std::endl;
    time_t end = time(nullptr);
    std::cout << "Real time: " << end - start << "s, " << (end - start) / 60 << "min" << std::endl;
    Finish();
    Simulator::Destroy();
}

void
SimHelper::Finish()
{
    NS_LOG_FUNCTION(this);
    if (!m_enableFlowMonitor)
    {
        return;
    }
    
    std::stringstream flowMonitorFname;
    flowMonitorFname << "flow-monitor-" << m_simName << ".xml";
    std::cout << "Simulation Done, Genrate FlowResult: " << flowMonitorFname.str() << std::endl;
    m_flowMonitorHelper.GetMonitor()->SerializeToXmlFile(ResolveOutputPath(flowMonitorFname.str()),
                                                         false,
                                                         false);
}

} // namespace hb

} // namespace ns3
