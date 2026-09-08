/*
 * Copyright (c) 2026
 */

#include "../applications/relative-port-traffic-loader.h"
#include "../helper/relative-port-udp-star-sim-helper.h"
#include "../helper/topology-config.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;

namespace
{

constexpr char kSimName[] = "star-sim-backbone-trace";

class BackboneTraceSimHelper : public ns3::hb::RelativePortUdpStarSimHelper
{
  public:
    BackboneTraceSimHelper(const std::string& simName, Time start, Time stop)
        : ns3::hb::RelativePortUdpStarSimHelper(simName, start, stop),
          m_enable8Qos(false),
          m_defaultTrafficClass(7)
    {
    }

    void SetTrafficClassPolicy(bool enable8Qos, uint32_t defaultTrafficClass)
    {
        m_enable8Qos = enable8Qos;
        m_defaultTrafficClass = defaultTrafficClass;
    }

    void SetupRouterPacketFilter() override
    {
        const uint32_t nTrafficClass = GetNTrafficClass();
        NS_ABORT_MSG_IF(nTrafficClass == 0, "TrafficManager nTrafficClass must be > 0");
        NS_ABORT_MSG_IF(m_defaultTrafficClass >= nTrafficClass,
                        "DefaultTrafficClass " << m_defaultTrafficClass
                                               << " must be smaller than nTrafficClass "
                                               << nTrafficClass);

        Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
        for (uint32_t i = 0; i < m_nHost; ++i)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            if (m_enable8Qos)
            {
                NS_ABORT_MSG_IF(nTrafficClass < 8,
                                "Enable8Qos requires at least 8 traffic classes");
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
                                            m_defaultTrafficClass);
            }
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }

  private:
    bool m_enable8Qos;
    uint32_t m_defaultTrafficClass;
};

std::string
RateToString(double rateGbps)
{
    std::ostringstream stream;
    stream << rateGbps << "Gbps";
    return stream.str();
}

bool
HasCommandLineValue(int argc, char* argv[], const std::string& name)
{
    const std::string flag = "--" + name;
    const std::string flagWithEquals = flag + "=";
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg(argv[i]);
        if (arg == flag || arg.rfind(flagWithEquals, 0) == 0)
        {
            return true;
        }
    }
    return false;
}

void
ApplyStarTopologyOverrides(ns3::hb::TopologyYamlConfig& topologyConfig,
                           uint32_t portCount,
                           bool overridePortCount,
                           double portRateGbps,
                           bool overridePortRate,
                           uint32_t linkDelayUs,
                           bool overrideLinkDelay,
                           uint32_t mtu,
                           bool overrideMtu,
                           uint32_t hostQueueMb,
                           bool overrideHostQueue)
{
    if (overridePortCount)
    {
        topologyConfig.topology.numHosts = portCount;
    }
    if (overridePortRate)
    {
        const std::string portRate = RateToString(portRateGbps);
        topologyConfig.links.hostToSwitchRate = portRate;
        topologyConfig.links.switchToHostRate = portRate;
    }
    if (overrideLinkDelay)
    {
        topologyConfig.links.delayUs = linkDelayUs;
    }
    if (overrideMtu)
    {
        topologyConfig.links.mtu = mtu;
    }
    if (overrideHostQueue)
    {
        topologyConfig.starTrafficManager.hostQueueDiscBytes = static_cast<uint64_t>(hostQueueMb)
                                                               << 20;
    }
}

void
ConfigBufferManagement(ns3::hb::RelativePortUdpStarSimHelper& simHelper,
                       const std::string& bm,
                       bool keepFixedConfig = false)
{
    if (!keepFixedConfig)
    {
        simHelper.SetSramBufferNum(64 << 10);
        simHelper.SetNDramChannel(16);
        simHelper.SetDramBufferSize(16 << 10);
        simHelper.SetDramBufferNum(256 << 10);
        simHelper.SetEgressBufferSize(64 << 10);
        simHelper.SetWCacheChunckNum(512);
        simHelper.SetWCacheChunckSize(1024);
    }

    if (strcasecmp(bm.c_str(), "dt-sram") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_ONLY);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (simHelper.ConfigureDtVariant(bm))
    {
    }
    else if (simHelper.ConfigureBbmVariant(bm))
    {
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
    else if (TrafficManagerConfig routerConfig = simHelper.GetRouterConfig();
             routerConfig.ConfigureThemisVariant(bm))
    {
        simHelper.SetRouterConfig(routerConfig);
    }
    else
    {
        NS_ABORT_MSG("Unsupported bm: " << bm);
    }
}

void
ValidateThemisPortwiseOverrides(ns3::hb::RelativePortUdpStarSimHelper& simHelper,
                                bool overrideSwapOutAlpha,
                                bool overrideSwapInAlpha,
                                double swapOutAlpha,
                                double swapInAlpha)
{
    if (!overrideSwapOutAlpha && !overrideSwapInAlpha)
    {
        return;
    }

    if (overrideSwapOutAlpha)
    {
        NS_ABORT_MSG_IF(!std::isfinite(swapOutAlpha), "ThemisPortwiseSwapOutAlpha must be finite");
        NS_ABORT_MSG_IF(swapOutAlpha <= 0.0,
                        "ThemisPortwiseSwapOutAlpha must be greater than zero");
    }
    if (overrideSwapInAlpha)
    {
        NS_ABORT_MSG_IF(!std::isfinite(swapInAlpha), "ThemisPortwiseSwapInAlpha must be finite");
        NS_ABORT_MSG_IF(swapInAlpha <= 0.0, "ThemisPortwiseSwapInAlpha must be greater than zero");
    }

    const TrafficManagerConfig& routerConfig = simHelper.GetRouterConfig();
    NS_ABORT_MSG_IF(routerConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS ||
                        routerConfig.themisVariant != TrafficManagerConfig::ThemisVariant::PORTWISE,
                    "ThemisPortwiseSwapOutAlpha and ThemisPortwiseSwapInAlpha overrides require "
                    "bm=themis-sbm-o<out>-i<in>");
    if (overrideSwapOutAlpha)
    {
        NS_ABORT_MSG_IF(routerConfig.themisPortwiseSwapOutAlpha != swapOutAlpha,
                        "ThemisPortwiseSwapOutAlpha " << swapOutAlpha
                                                      << " does not match the "
                                                         "BM's encoded swap-out alpha "
                                                      << routerConfig.themisPortwiseSwapOutAlpha
                                                      << "; change the BM name");
    }
    if (overrideSwapInAlpha)
    {
        NS_ABORT_MSG_IF(routerConfig.themisPortwiseSwapInAlpha != swapInAlpha,
                        "ThemisPortwiseSwapInAlpha " << swapInAlpha
                                                     << " does not match the "
                                                        "BM's encoded swap-in alpha "
                                                     << routerConfig.themisPortwiseSwapInAlpha
                                                     << "; change the BM name");
    }
}

static void
RunSelfTest()
{
    namespace fs = std::filesystem;

    const fs::path testDir = fs::temp_directory_path() / "ns3-backbone-trace-selftest";
    fs::remove_all(testDir);
    fs::create_directories(testDir);

    std::ostringstream header;
    header << "time_us";
    for (uint32_t dst = 0; dst < 32; ++dst)
    {
        header << ",port" << dst << "_bytes";
    }
    header << "\n";

    for (uint32_t src = 0; src < 32; ++src)
    {
        const std::string filename =
            src == 31 ? "trace-31.csv" : "port" + std::to_string(src) + ".csv";
        std::ofstream output(testDir / filename);
        output << header.str() << (src == 31 ? 20 : 10);
        for (uint32_t dst = 0; dst < 32; ++dst)
        {
            uint64_t bytes = dst == src ? 900 : 0;
            if (src == 0 && dst == 1)
            {
                bytes = 1500;
            }
            else if (src == 31 && dst == 0)
            {
                bytes = 2000;
            }
            output << "," << bytes;
        }
        output << "\n";
    }

    const auto scenario = ns3::hb::LoadRelativePortTrafficScenario(testDir.string(), 32);
    NS_ABORT_MSG_IF(scenario.numPorts != 32, "expected 32 ports");
    NS_ABORT_MSG_IF(scenario.flows[0][1].events.size() != 1, "expected 0->1 event");
    NS_ABORT_MSG_IF(scenario.flows[0][1].events[0].bytes != 1500, "expected 0->1 bytes");
    NS_ABORT_MSG_IF(scenario.flows[31][0].events.size() != 1, "expected absolute 31->0 event");
    NS_ABORT_MSG_IF(scenario.flows[31][0].events[0].time != MicroSeconds(20),
                    "expected absolute-destination time at 20us");

    NS_ABORT_MSG_IF(!scenario.flows[0][0].events.empty(), "expected self traffic to be ignored");
    NS_ABORT_MSG_IF(scenario.totalBytesPerSource[0] != 1500,
                    "expected source total to exclude self traffic");
    NS_ABORT_MSG_IF(scenario.flows[0][1].totalBytes != 1500,
                    "expected 0->1 flow size to equal the CSV byte count");
    NS_ABORT_MSG_IF(scenario.flows[31][0].totalBytes != 2000,
                    "expected 31->0 flow size to equal the CSV byte count");
}

} // namespace

namespace ns3
{
namespace hb
{
NS_LOG_COMPONENT_DEFINE("StarSimBackboneTrace");
} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    std::string csvDir;
    std::string simName = kSimName;
    std::string outputDir;
    std::string bm = "dt";
    std::string topologyYaml;
    double portRateGbps = 30.0;
    uint32_t portCount = 0;
    uint32_t linkDelayUs = 1;
    uint32_t mtu = 1500;
    uint32_t pktSize = 1472;
    uint32_t measureWindowUs = 1;
    uint32_t tracePortCount = 3;
    uint32_t hostQueueMb = 64;
    uint32_t drainGuardUs = 500;
    uint32_t defaultTrafficClass = 7;
    const TrafficManagerConfig defaultTrafficManagerConfig;
    double themisPortwiseSwapOutAlpha = defaultTrafficManagerConfig.themisPortwiseSwapOutAlpha;
    double themisPortwiseSwapInAlpha = defaultTrafficManagerConfig.themisPortwiseSwapInAlpha;
    std::string flowStartMode = "random";
    double flowStartMeanUs = 0.0;
    bool enable8Qos = false;
    bool enableTracing = true;
    bool aggregate = false;
    bool selfTest = false;

    const bool overridePortRate = HasCommandLineValue(argc, argv, "PortRateGbps");
    const bool overridePortCount = HasCommandLineValue(argc, argv, "PortCount");
    const bool overrideLinkDelay = HasCommandLineValue(argc, argv, "LinkDelayUs");
    const bool overrideMtu = HasCommandLineValue(argc, argv, "Mtu");
    const bool overrideHostQueue = HasCommandLineValue(argc, argv, "HostQueueMb");
    const bool overrideThemisPortwiseSwapOutAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapOutAlpha");
    const bool overrideThemisPortwiseSwapInAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapInAlpha");

    CommandLine cmd(__FILE__);
    cmd.AddValue("CsvDir",
                 "Directory containing one absolute-destination CSV file per source.",
                 csvDir);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("OutputDir", "Directory for flow monitor and trace outputs.", outputDir);
    cmd.AddValue("bm",
                 "Type of buffer management scheme; Themis portwise variants use "
                 "themis-sbm-o<out>-i<in>.",
                 bm);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("PortRateGbps", "Per-port simulation line rate in Gbps.", portRateGbps);
    cmd.AddValue("PortCount",
                 "Number of star ports / hosts. Set to 0 to use TopologyYaml.",
                 portCount);
    cmd.AddValue("LinkDelayUs",
                 "One-way link delay in microseconds when TopologyYaml is empty.",
                 linkDelayUs);
    cmd.AddValue("Mtu", "Link MTU in bytes when TopologyYaml is empty.", mtu);
    cmd.AddValue("PktSize", "UDP payload size in bytes used by OnOffApplication.", pktSize);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("TracePortCount", "Number of initial switch ports to trace.", tracePortCount);
    cmd.AddValue("HostQueueMb",
                 "Per-host sender queue size in MiB when TopologyYaml is empty.",
                 hostQueueMb);
    cmd.AddValue("DrainGuardUs",
                 "Extra drain guard time after the last traffic event in microseconds.",
                 drainGuardUs);
    cmd.AddValue("Enable8Qos", "Map UDP destination ports across 8 traffic classes.", enable8Qos);
    cmd.AddValue("FlowStartMode",
                 "Flow start offset mode: random, load-aware, load-aware-incast, or zero.",
                 flowStartMode);
    cmd.AddValue("FlowStartMeanUs",
                 "Random-mode mean or load-aware total idle budget in microseconds; "
                 "load-aware-incast computes a bounded safe-window mean internally using a "
                 "95% completion target; 0 selects auto.",
                 flowStartMeanUs);
    cmd.AddValue("DefaultTrafficClass",
                 "Traffic class used when Enable8Qos is false.",
                 defaultTrafficClass);
    cmd.AddValue("ThemisPortwiseSwapOutAlpha",
                 "Themis portwise swap-out alpha; must match the value encoded in "
                 "bm=themis-sbm-o<out>-i<in>.",
                 themisPortwiseSwapOutAlpha);
    cmd.AddValue("ThemisPortwiseSwapInAlpha",
                 "Themis portwise swap-in alpha; must match the value encoded in "
                 "bm=themis-sbm-o<out>-i<in>.",
                 themisPortwiseSwapInAlpha);
    cmd.AddValue("EnableTracing", "Enable the normal star-sim tracing path.", enableTracing);
    cmd.AddValue("Aggregate",
                 "Aggregate all trace bins into one finite flow per source/destination.",
                 aggregate);
    cmd.AddValue("SelfTest", "Run the trace scenario self-test.", selfTest);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    NS_ABORT_MSG_IF(csvDir.empty(), "CsvDir is required");
    NS_ABORT_MSG_IF(portRateGbps <= 0.0, "PortRateGbps must be positive");

    ns3::hb::TopologyYamlConfig topologyConfig;
    NS_ABORT_MSG_IF(flowStartMode != "random" && flowStartMode != "load-aware" &&
                        flowStartMode != "load-aware-incast" && flowStartMode != "zero",
                    "FlowStartMode must be random, load-aware, load-aware-incast, or zero");
    NS_ABORT_MSG_IF(!std::isfinite(flowStartMeanUs) || flowStartMeanUs < 0.0,
                    "FlowStartMeanUs must be finite and non-negative");
    const bool loadAwareFlowStartTimes = flowStartMode == "load-aware";
    const bool loadAwareIncastFlowStartTimes = flowStartMode == "load-aware-incast";
    NS_ABORT_MSG_IF(loadAwareFlowStartTimes && flowStartMeanUs <= 0.0,
                    "FlowStartMeanUs must be positive in load-aware mode");
    NS_ABORT_MSG_IF(loadAwareIncastFlowStartTimes && flowStartMeanUs != 0.0,
                    "FlowStartMeanUs must be zero in load-aware-incast mode");
    const bool randomizeFlowStartTimes = flowStartMode == "random";
    bool hasTopologyYaml = false;
    if (!topologyYaml.empty())
    {
        topologyConfig = ns3::hb::LoadTopologyYaml(topologyYaml);
        hasTopologyYaml = true;
        if (!overridePortCount)
        {
            portCount = topologyConfig.topology.numHosts;
        }
        ApplyStarTopologyOverrides(topologyConfig,
                                   portCount,
                                   overridePortCount,
                                   portRateGbps,
                                   overridePortRate,
                                   linkDelayUs,
                                   overrideLinkDelay,
                                   mtu,
                                   overrideMtu,
                                   hostQueueMb,
                                   overrideHostQueue);
    }
    else if (portCount == 0)
    {
        portCount = 32;
    }
    NS_ABORT_MSG_IF(portCount == 0, "PortCount must be positive");

    const auto scenario = ns3::hb::LoadRelativePortTrafficScenario(csvDir, portCount);
    const DataRate portRate = hasTopologyYaml ? DataRate(topologyConfig.links.hostToSwitchRate)
                                              : DataRate(RateToString(portRateGbps));
    const Time simStart = Seconds(0);
    const Time simStop = scenario.lastEventTime +
                         ns3::hb::EstimateRelativePortDrainTime(scenario, portRate) +
                         MicroSeconds(drainGuardUs);

    BackboneTraceSimHelper simHelper(simName, simStart, simStop);
    if (hasTopologyYaml)
    {
        ns3::hb::ApplyStarTopologyConfig(simHelper, topologyConfig);
    }
    else
    {
        simHelper.ConfigTopology(portCount, portRate, portRate, MicroSeconds(linkDelayUs));
        simHelper.SetMTU(mtu);
        simHelper.SetHostQueueDiscBytes(static_cast<uint64_t>(hostQueueMb) << 20);
    }
    simHelper.SetPktSize(pktSize);
    simHelper.SetAggregateFlows(aggregate);
    simHelper.SetRandomizeFlowStartTimes(randomizeFlowStartTimes);
    simHelper.SetLoadAwareFlowStartTimes(loadAwareFlowStartTimes);
    simHelper.SetLoadAwareIncastFlowStartTimes(loadAwareIncastFlowStartTimes);
    simHelper.SetFlowStartMean(MicroSeconds(flowStartMeanUs));
    simHelper.SetTrafficClassPolicy(enable8Qos, defaultTrafficClass);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    ConfigBufferManagement(simHelper, bm, hasTopologyYaml);
    ValidateThemisPortwiseOverrides(simHelper,
                                    overrideThemisPortwiseSwapOutAlpha,
                                    overrideThemisPortwiseSwapInAlpha,
                                    themisPortwiseSwapOutAlpha,
                                    themisPortwiseSwapInAlpha);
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
