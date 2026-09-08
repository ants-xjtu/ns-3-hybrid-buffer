/*
 * Copyright (c) 2026
 */

#include "../applications/traffic-matrix-app-helper.h"
#include "../applications/traffic-matrix-scenario.h"
#include "../helper/matrix-star-sim-helper.h"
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
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;

namespace
{

constexpr char kSimName[] = "star-sim-backbone-matrix";

class BackboneMatrixSimHelper : public ns3::hb::MatrixStarSimHelper
{
  public:
    BackboneMatrixSimHelper(const std::string& simName, Time start, Time stop)
        : ns3::hb::MatrixStarSimHelper(simName, start, stop),
          m_defaultTrafficClass(7)
    {
    }

    void SetDefaultTrafficClass(uint32_t defaultTrafficClass)
    {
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
        for (uint32_t port = 0; port < m_nHost; ++port)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(port));
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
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
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }

  private:
    uint32_t m_defaultTrafficClass;
};

struct DefaultMemoryConfig
{
    uint32_t sramBufferNum = 64 << 10;
    uint32_t dramChannelNum = 16;
    uint32_t dramBufferSize = 16 << 10;
    uint32_t dramBufferNum = 256 << 10;
    uint32_t wcacheChunkSize = 1 << 10;
    uint32_t wcacheChunkNum = 512;
    const char* dramConfigPath = "switch_HBM_config_16ch.yaml";
};

std::string
RateToString(double rateGbps)
{
    std::ostringstream stream;
    stream << rateGbps << "Gbps";
    return stream.str();
}

uint32_t
ExpectedPortsForMatrixKind(const std::string& matrixKind)
{
    if (matrixKind == "auto")
    {
        return 0;
    }
    if (matrixKind == "geant22")
    {
        return 22;
    }
    if (matrixKind == "germany50" || matrixKind == "germany50-dfn")
    {
        return 50;
    }

    NS_FATAL_ERROR("Unknown MatrixKind '" << matrixKind
                                          << "'. Use auto, geant22, germany50, or germany50-dfn.");
    return 0;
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
                           double portRateGbps,
                           bool overridePortRate,
                           uint32_t linkDelayUs,
                           bool overrideLinkDelay,
                           uint32_t mtu,
                           bool overrideMtu,
                           uint32_t hostQueueMb,
                           bool overrideHostQueue)
{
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

std::string
FormatFlowSize(uint64_t bytes)
{
    constexpr const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    uint32_t unitIndex = 0;
    while (value >= 1000.0 && unitIndex < std::size(units) - 1)
    {
        value /= 1000.0;
        ++unitIndex;
    }

    std::ostringstream stream;
    stream << std::fixed
           << std::setprecision(value < 10.0    ? 2
                                : value < 100.0 ? 1
                                                : 0)
           << value << units[unitIndex];
    return stream.str();
}

void
PrintGeneratedTrafficPlans(const ns3::hb::TrafficMatrixScenario& scenario,
                           uint32_t pktSize,
                           uint32_t mtu,
                           double matrixRateScale,
                           double senderLinkRateGbps,
                           Time flowStartTime,
                           Time flowStopTime,
                           ns3::hb::MatrixFlowStartMode flowStartMode,
                           Time flowStartMean,
                           double destinationEgressRateGbps,
                           const std::string& outputDir)
{
    const auto plans = ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario,
                                                                  pktSize,
                                                                  matrixRateScale,
                                                                  senderLinkRateGbps,
                                                                  flowStartTime,
                                                                  flowStopTime,
                                                                  flowStartMode,
                                                                  flowStartMean,
                                                                  destinationEgressRateGbps);

    std::ofstream flowCsv;
    if (!outputDir.empty())
    {
        std::filesystem::create_directories(outputDir);
        const std::filesystem::path flowCsvPath =
            std::filesystem::path(outputDir) / "generated-traffic-flows.csv";
        flowCsv.open(flowCsvPath);
        NS_ABORT_MSG_IF(!flowCsv.is_open(), "Failed to open " << flowCsvPath);
        flowCsv
            << "src_port,dst_port,start_time_us,flow_size_bytes,pkt_size_bytes,mtu_size_bytes\n";
    }

    for (const auto& plan : plans)
    {
        const long double payloadBudget = static_cast<long double>(plan.targetWireBytes) *
                                          static_cast<long double>(plan.pktSize) /
                                          static_cast<long double>(mtu);
        const uint64_t maxBytes =
            std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(payloadBudget)));

        std::cout << "[traffic-flow] src_port=" << plan.srcId << " dst_port=" << plan.dstId
                  << " start_time=" << plan.startTime.GetMicroSeconds() << "us"
                  << " flow_size=" << FormatFlowSize(maxBytes) << " pkt_size=" << plan.pktSize
                  << "B" << " mtu_size=" << mtu << "B" << std::endl;
        if (flowCsv.is_open())
        {
            flowCsv << plan.srcId << ',' << plan.dstId << ',' << plan.startTime.GetMicroSeconds()
                    << ',' << maxBytes << ',' << plan.pktSize << ',' << mtu << '\n';
        }
    }
}

void
ConfigBufferManagement(ns3::hb::MatrixStarSimHelper& simHelper,
                       const std::string& bm,
                       bool keepFixedConfig)
{
    if (!keepFixedConfig)
    {
        const DefaultMemoryConfig memoryConfig;
        std::string dramConfigPath = memoryConfig.dramConfigPath;
        simHelper.SetSramBufferNum(memoryConfig.sramBufferNum);
        simHelper.SetNDramChannel(memoryConfig.dramChannelNum);
        simHelper.SetDramBufferSize(memoryConfig.dramBufferSize);
        simHelper.SetDramBufferNum(memoryConfig.dramBufferNum);
        simHelper.SetWCacheChunckSize(memoryConfig.wcacheChunkSize);
        simHelper.SetWCacheChunckNum(memoryConfig.wcacheChunkNum);
        simHelper.SetDramConfigPath(dramConfigPath);
    }

    if (simHelper.ConfigureDtVariant(bm))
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
ValidateThemisPortwiseOverrides(ns3::hb::MatrixStarSimHelper& simHelper,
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

} // namespace

namespace ns3
{
namespace hb
{
NS_LOG_COMPONENT_DEFINE("StarSimBackboneMatrix");
} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    std::string matrixFile;
    std::string matrixKind = "auto";
    std::string simName = kSimName;
    std::string bm = "dt";
    std::string outputDir;
    std::string topologyYaml;
    double portRateGbps = 100.0;
    uint32_t linkDelayUs = 1;
    uint32_t mtu = 1000;
    uint32_t pktSize = 972;
    uint32_t defaultTrafficClass = 7;
    uint32_t measureWindowUs = 1;
    uint32_t tracePortCount = 3;
    uint32_t portCount = 0;
    uint32_t hostQueueMb = 64;
    uint32_t drainGuardUs = 10000;
    std::string flowStartMode = "random";
    double flowStartMeanUs = 0.0;
    const TrafficManagerConfig defaultTrafficManagerConfig;
    double themisPortwiseSwapOutAlpha = defaultTrafficManagerConfig.themisPortwiseSwapOutAlpha;
    double themisPortwiseSwapInAlpha = defaultTrafficManagerConfig.themisPortwiseSwapInAlpha;
    bool enableTracing = true;
    bool selfTest = false;
    double matrixRateScale = 1.0;

    const bool overridePortRate = HasCommandLineValue(argc, argv, "PortRateGbps");
    const bool overrideLinkDelay = HasCommandLineValue(argc, argv, "LinkDelayUs");
    const bool overrideMtu = HasCommandLineValue(argc, argv, "Mtu");
    const bool overrideHostQueue = HasCommandLineValue(argc, argv, "HostQueueMb");
    const bool overrideThemisPortwiseSwapOutAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapOutAlpha");
    const bool overrideThemisPortwiseSwapInAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapInAlpha");

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("MatrixFile", "Path to the converted traffic matrix text file.", matrixFile);
    cmd.AddValue("MatrixKind", "auto, geant22, germany50, or germany50-dfn.", matrixKind);
    cmd.AddValue("bm",
                 "Type of buffer management scheme; Themis portwise variants use "
                 "themis-sbm-o<out>-i<in>.",
                 bm);
    cmd.AddValue("OutputDir", "Directory for flow monitor and trace outputs.", outputDir);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("PortRateGbps",
                 "Per-port line rate in Gbps; overrides TopologyYaml when supplied.",
                 portRateGbps);
    cmd.AddValue("LinkDelayUs",
                 "One-way link delay in microseconds; overrides TopologyYaml when supplied.",
                 linkDelayUs);
    cmd.AddValue("Mtu", "Link MTU in bytes; overrides TopologyYaml when supplied.", mtu);
    cmd.AddValue("PktSize", "UDP payload size in bytes.", pktSize);
    cmd.AddValue("DefaultTrafficClass",
                 "Traffic class assigned to all matrix UDP flows.",
                 defaultTrafficClass);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("TracePortCount", "Number of initial switch ports to trace.", tracePortCount);
    cmd.AddValue("PortCount",
                 "Number of logical ports; values above matrix ports preserve one-to-one mappings "
                 "and leave extra ports idle; 0 keeps all matrix ports.",
                 portCount);
    cmd.AddValue(
        "MatrixRateScale",
        "Multiplier applied to each traffic-matrix entry before building MaxBytes UDP flows.",
        matrixRateScale);
    cmd.AddValue("HostQueueMb",
                 "Per-host sender queue size in MiB; overrides TopologyYaml when supplied.",
                 hostQueueMb);
    cmd.AddValue("DrainGuardUs",
                 "Extra drain guard time after the last traffic epoch in microseconds.",
                 drainGuardUs);
    cmd.AddValue("FlowStartMode",
                 "Flow start mode: random, load-aware, load-aware-incast, or zero.",
                 flowStartMode);
    cmd.AddValue("FlowStartMeanUs",
                 "Mean flow start offset in microseconds; 0 selects the automatic random mean, "
                 "while load-aware mode requires a positive total idle budget; incast requires "
                 "auto.",
                 flowStartMeanUs);
    cmd.AddValue("ThemisPortwiseSwapOutAlpha",
                 "Themis portwise swap-out alpha; must match the value encoded in "
                 "bm=themis-sbm-o<out>-i<in>.",
                 themisPortwiseSwapOutAlpha);
    cmd.AddValue("ThemisPortwiseSwapInAlpha",
                 "Themis portwise swap-in alpha; must match the value encoded in "
                 "bm=themis-sbm-o<out>-i<in>.",
                 themisPortwiseSwapInAlpha);
    cmd.AddValue("EnableTracing", "Enable the normal star-sim tracing path.", enableTracing);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        return 0;
    }

    NS_ABORT_MSG_IF(matrixFile.empty(), "MatrixFile is required");
    NS_ABORT_MSG_IF(portRateGbps <= 0.0, "PortRateGbps must be positive");
    NS_ABORT_MSG_IF(flowStartMode != "random" && flowStartMode != "load-aware" &&
                        flowStartMode != "load-aware-incast" && flowStartMode != "zero",
                    "FlowStartMode must be random, load-aware, load-aware-incast, or zero");
    NS_ABORT_MSG_IF(!std::isfinite(flowStartMeanUs) || flowStartMeanUs < 0.0,
                    "FlowStartMeanUs must be finite and non-negative");
    if (flowStartMode == "load-aware")
    {
        NS_ABORT_MSG_IF(flowStartMeanUs <= 0.0,
                        "FlowStartMeanUs must be positive in load-aware mode");
    }
    if (flowStartMode == "load-aware-incast")
    {
        NS_ABORT_MSG_IF(flowStartMeanUs > 0.0,
                        "FlowStartMeanUs must be auto in load-aware-incast mode");
    }
    ns3::hb::MatrixFlowStartMode parsedFlowStartMode;
    if (flowStartMode == "random")
    {
        parsedFlowStartMode = ns3::hb::MatrixFlowStartMode::RANDOM;
    }
    else if (flowStartMode == "load-aware")
    {
        parsedFlowStartMode = ns3::hb::MatrixFlowStartMode::LOAD_AWARE;
    }
    else if (flowStartMode == "load-aware-incast")
    {
        parsedFlowStartMode = ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST;
    }
    else
    {
        parsedFlowStartMode = ns3::hb::MatrixFlowStartMode::ZERO;
    }
    const Time flowStartMean = Seconds(flowStartMeanUs / 1e6);

    const auto originalScenario = ns3::hb::LoadTrafficMatrixScenario(matrixFile);
    const uint32_t expectedPorts = ExpectedPortsForMatrixKind(matrixKind);
    NS_ABORT_MSG_IF(expectedPorts != 0 && originalScenario.numPorts != expectedPorts,
                    "MatrixKind " << matrixKind << " expects " << expectedPorts
                                  << " ports, but MatrixFile has " << originalScenario.numPorts);
    NS_ABORT_MSG_IF(originalScenario.epochs.empty(), "MatrixFile has no epochs");
    if (portCount == 0)
    {
        portCount = originalScenario.numPorts;
    }
    const auto portSelection = ns3::hb::ReduceTrafficMatrixPorts(originalScenario, portCount);
    const auto& scenario = portSelection.scenario;

    const Time simStart = Seconds(0);
    const Time simStop = scenario.epochs.back().stopTime + MicroSeconds(drainGuardUs);
    BackboneMatrixSimHelper simHelper(simName, simStart, simStop);
    uint32_t effectiveMtu = mtu;
    double effectivePortRateGbps = portRateGbps;
    double effectiveDestinationEgressRateGbps = portRateGbps;

    if (!topologyYaml.empty())
    {
        const auto topologyConfig = ns3::hb::LoadTopologyYaml(topologyYaml);
        auto selectedTopologyConfig = topologyConfig;
        selectedTopologyConfig.topology.numHosts = scenario.numPorts;
        ApplyStarTopologyOverrides(selectedTopologyConfig,
                                   portRateGbps,
                                   overridePortRate,
                                   linkDelayUs,
                                   overrideLinkDelay,
                                   mtu,
                                   overrideMtu,
                                   hostQueueMb,
                                   overrideHostQueue);
        ns3::hb::ApplyStarTopologyConfig(simHelper, selectedTopologyConfig);
        effectiveMtu = selectedTopologyConfig.links.mtu;
        effectivePortRateGbps =
            DataRate(selectedTopologyConfig.links.hostToSwitchRate).GetBitRate() / 1e9;
        effectiveDestinationEgressRateGbps =
            DataRate(selectedTopologyConfig.links.switchToHostRate).GetBitRate() / 1e9;
    }
    else
    {
        const DataRate portRate(RateToString(portRateGbps));
        simHelper.ConfigTopology(scenario.numPorts, portRate, portRate, MicroSeconds(linkDelayUs));
        simHelper.SetMTU(mtu);
        simHelper.SetHostQueueDiscBytes(static_cast<uint64_t>(hostQueueMb) << 20);
    }

    simHelper.SetPktSize(pktSize);
    simHelper.SetDefaultTrafficClass(defaultTrafficClass);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetMatrixRateScale(matrixRateScale);
    simHelper.SetFlowStartMode(parsedFlowStartMode);
    simHelper.SetFlowStartMean(flowStartMean);
    PrintGeneratedTrafficPlans(scenario,
                               pktSize,
                               effectiveMtu,
                               matrixRateScale,
                               effectivePortRateGbps,
                               simStart,
                               simStop,
                               parsedFlowStartMode,
                               flowStartMean,
                               effectiveDestinationEgressRateGbps,
                               outputDir);
    ConfigBufferManagement(simHelper, bm, !topologyYaml.empty());
    ValidateThemisPortwiseOverrides(simHelper,
                                    overrideThemisPortwiseSwapOutAlpha,
                                    overrideThemisPortwiseSwapInAlpha,
                                    themisPortwiseSwapOutAlpha,
                                    themisPortwiseSwapInAlpha);
    simHelper.SetTrafficMatrixScenario(scenario);

    if (enableTracing)
    {
        std::vector<uint32_t> tracePorts;
        const uint32_t portsToTrace = std::min(tracePortCount, scenario.numPorts);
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
