/*
 * Copyright (c) 2026
 */

#include "../applications/incremental-udp-application.h"
#include "../applications/relative-port-traffic-loader.h"
#include "../helper/relative-port-udp-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;

namespace
{

constexpr char kSimName[] = "star-sim-test-relative-udp-16MB-dt-8";
constexpr uint32_t kSramBufferNum = 65536;
constexpr bool kSpreadAcrossEightTrafficClasses = false;
constexpr uint32_t kFixedTrafficClass = 0;

class RelativeUdpVariantSimHelper : public ns3::hb::RelativePortUdpStarSimHelper
{
  public:
    RelativeUdpVariantSimHelper(Time start, Time stop)
        : ns3::hb::RelativePortUdpStarSimHelper(kSimName, start, stop)
    {
    }

    void SetupRouterPacketFilter() override
    {
        Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
        for (uint32_t i = 0; i < m_nHost; ++i)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            if (kSpreadAcrossEightTrafficClasses)
            {
                for (uint32_t dport = 0; dport <= 65535; ++dport)
                {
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
            }
            else
            {
                rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            Ipv4Address::GetZero(),
                                            Ipv4Address::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            0,
                                            0xffff,
                                            0,
                                            0xffff,
                                            kFixedTrafficClass);
            }
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }
};

std::string
RateToString(double rateGbps)
{
    std::ostringstream stream;
    stream << rateGbps << "Gbps";
    return stream.str();
}

void
ConfigBufferManagement(ns3::hb::RelativePortUdpStarSimHelper& simHelper, const std::string& bm)
{
    simHelper.SetSramBufferNum(kSramBufferNum); // 16MB sram
    simHelper.SetNDramChannel(16); // 4GB HBM with 2Tbps throughput
    simHelper.SetDramBufferSize(16 << 10); // 16KB dram buffer
    simHelper.SetDramBufferNum(256 << 10); // 256K buffers
    simHelper.SetEgressBufferSize(64 << 10); // 32KB
    simHelper.SetWCacheChunckNum(512); // 128KB wcache
    simHelper.SetWCacheChunckSize(1024);
    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::OCCAMY);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::PUSHOUT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
    }
    else if (strcasecmp(bm.c_str(), "themis") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::THEMIS);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
    }
}

static void
RunSelfTest()
{
    namespace fs = std::filesystem;

    const fs::path testDir =
        fs::temp_directory_path() / "ns3-relative-port-udp-selftest";
    fs::remove_all(testDir);
    fs::create_directories(testDir);

    const std::string header =
        "time_us,port0_bytes,port1_bytes,port2_bytes,port3_bytes,port4_bytes,port5_bytes,"
        "port6_bytes,port7_bytes,port8_bytes,port9_bytes,port10_bytes,port11_bytes,"
        "port12_bytes,port13_bytes,port14_bytes,port15_bytes,port16_bytes,port17_bytes,"
        "port18_bytes,port19_bytes,port20_bytes,port21_bytes,port22_bytes,port23_bytes,"
        "port24_bytes,port25_bytes,port26_bytes,port27_bytes,port28_bytes,port29_bytes,"
        "port30_bytes\n";

    for (uint32_t src = 0; src < 32; ++src)
    {
        std::ofstream output(testDir / ("port" + std::to_string(src) + ".csv"));
        output << header;
        if (src == 0)
        {
            output << "10,1500,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n";
        }
        else if (src == 31)
        {
            output << "20,2000,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n";
        }
        else
        {
            output << "10,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n";
        }
    }

    const auto scenario = ns3::hb::LoadRelativePortTrafficScenario(testDir.string(), 32);
    NS_ABORT_MSG_IF(scenario.numPorts != 32, "expected 32 ports");
    NS_ABORT_MSG_IF(scenario.flows[0][1].events.size() != 1, "expected 0->1 event");
    NS_ABORT_MSG_IF(scenario.flows[0][1].events[0].bytes != 1500, "expected 0->1 bytes");
    NS_ABORT_MSG_IF(scenario.flows[31][0].events.size() != 1, "expected wrap-around 31->0 event");
    NS_ABORT_MSG_IF(scenario.flows[31][0].events[0].time != MicroSeconds(20),
                    "expected wrap-around time at 20us");
    NS_ABORT_MSG_IF(scenario.totalBytesPerSource[0] != 1500, "expected source 0 total bytes");
    NS_ABORT_MSG_IF(scenario.totalBytesPerSource[31] != 2000, "expected source 31 total bytes");

    Ptr<ns3::hb::IncrementalUdpApplication> app = CreateObject<ns3::hb::IncrementalUdpApplication>();
    app->AddBytes(4096);
    NS_ABORT_MSG_IF(app->GetPendingBytes() != 4096, "expected pending bytes to increase");
    app->AddBytes(512);
    NS_ABORT_MSG_IF(app->GetPendingBytes() != 4608, "expected pending bytes to accumulate");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    std::string csvDir;
    std::string outputDir;
    std::string bm = "DT";
    double portRateGbps = 30.0;
    uint32_t portCount = 32;
    uint32_t linkDelayUs = 1;
    uint32_t mtu = 1500;
    uint32_t pktSize = 1472;
    uint32_t measureWindowUs = 1;
    uint32_t tracePortCount = 3;
    uint32_t hostQueueMb = 64;
    uint32_t drainGuardUs = 500;
    bool enableTracing = true;
    bool selfTest = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("CsvDir", "Directory containing one per-source relative-traffic CSV file.", csvDir);
    cmd.AddValue("OutputDir", "Directory for flow monitor and trace outputs.", outputDir);
    cmd.AddValue("bm", "Type of buffer management scheme.", bm);
    cmd.AddValue("PortRateGbps", "Per-port line rate in Gbps.", portRateGbps);
    cmd.AddValue("PortCount", "Number of star ports / hosts.", portCount);
    cmd.AddValue("LinkDelayUs", "One-way link delay in microseconds.", linkDelayUs);
    cmd.AddValue("Mtu", "Link MTU in bytes.", mtu);
    cmd.AddValue("PktSize", "UDP payload size in bytes used by the incremental sender.", pktSize);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("TracePortCount", "Number of initial switch ports to trace.", tracePortCount);
    cmd.AddValue("HostQueueMb",
                 "Per-host sender queue size in MiB to absorb source-side oversubscription.",
                 hostQueueMb);
    cmd.AddValue("DrainGuardUs",
                 "Extra drain guard time after the last traffic event in microseconds.",
                 drainGuardUs);
    cmd.AddValue("EnableTracing", "Enable the normal star-sim tracing path.", enableTracing);
    cmd.AddValue("SelfTest", "Run the relative UDP self-test.", selfTest);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    NS_ABORT_MSG_IF(csvDir.empty(), "CsvDir is required");
    const auto scenario = ns3::hb::LoadRelativePortTrafficScenario(csvDir, portCount);
    const DataRate portRate(RateToString(portRateGbps));
    const Time simStart = Seconds(0);
    const Time simStop =
        scenario.lastEventTime + ns3::hb::EstimateRelativePortDrainTime(scenario, portRate) +
        MicroSeconds(drainGuardUs);

    RelativeUdpVariantSimHelper simHelper(simStart, simStop);
    simHelper.ConfigTopology(portCount, portRate, portRate, MicroSeconds(linkDelayUs));
    simHelper.SetMTU(mtu);
    simHelper.SetPktSize(pktSize);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetHostQueueDiscBytes(static_cast<uint64_t>(hostQueueMb) << 20);
    ConfigBufferManagement(simHelper, bm);
    simHelper.SetScenario(scenario);

    if (enableTracing)
    {
        std::vector<uint32_t> tracePorts;
        const uint32_t portsToTrace = std::min(tracePortCount, portCount);
        for (uint32_t port = 0; port < portsToTrace; ++port)
        {
            tracePorts.push_back(port);
        }
        simHelper.SetTracePorts(tracePorts);
        simHelper.EnableAllTracing(MicroSeconds(measureWindowUs));
    }

    simHelper.Run();
    return 0;
}
