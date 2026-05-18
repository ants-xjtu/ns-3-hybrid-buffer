/*
 * Copyright (c) 2026
 */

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
#include <sstream>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;

namespace
{

constexpr char kSimName[] = "star-sim-backbone-matrix";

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

void
ApplyStarTopologyConfigWithRate(ns3::hb::MatrixStarSimHelper& simHelper,
                                const ns3::hb::TopologyYamlConfig& topologyConfig,
                                double portRateGbps)
{
    ns3::hb::ApplyStarTopologyConfig(simHelper, topologyConfig);
    const DataRate portRate(RateToString(portRateGbps));
    simHelper.ConfigTopology(topologyConfig.topology.numHosts,
                             portRate,
                             portRate,
                             MicroSeconds(topologyConfig.links.delayUs));
    simHelper.SetMTU(topologyConfig.links.mtu);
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
    else
    {
        NS_ABORT_MSG("Unsupported bm: " << bm);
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
    std::string bm = "dt-evict";
    std::string outputDir;
    std::string topologyYaml;
    double portRateGbps = 100.0;
    uint32_t linkDelayUs = 1;
    uint32_t pktSize = 1000;
    uint32_t measureWindowUs = 1;
    uint32_t tracePortCount = 3;
    uint32_t meanOnTimeUs = 50;
    uint32_t hostQueueMb = 64;
    bool enableTracing = true;
    bool selfTest = false;
    double matrixRateScale = 1.0;
    double paretoHurst = 0.8;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("MatrixFile", "Path to the converted traffic matrix text file.", matrixFile);
    cmd.AddValue("MatrixKind", "auto, geant22, germany50, or germany50-dfn.", matrixKind);
    cmd.AddValue("bm", "Type of buffer management scheme.", bm);
    cmd.AddValue("OutputDir", "Directory for flow monitor and trace outputs.", outputDir);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("PortRateGbps", "Per-port simulation line rate in Gbps.", portRateGbps);
    cmd.AddValue("LinkDelayUs",
                 "One-way link delay in microseconds when TopologyYaml is empty.",
                 linkDelayUs);
    cmd.AddValue("PktSize", "UDP payload size in bytes.", pktSize);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("TracePortCount", "Number of initial switch ports to trace.", tracePortCount);
    cmd.AddValue("MatrixRateScale",
                 "Multiplier applied to each traffic-matrix entry before building OnOff traffic.",
                 matrixRateScale);
    cmd.AddValue("MeanOnTimeUs",
                 "Mean OnTime in microseconds for Pareto On periods.",
                 meanOnTimeUs);
    cmd.AddValue("ParetoHurst",
                 "Target Hurst parameter used to derive the Pareto shape for OnTime.",
                 paretoHurst);
    cmd.AddValue("HostQueueMb",
                 "Per-host sender queue size in MiB when TopologyYaml is empty.",
                 hostQueueMb);
    cmd.AddValue("EnableTracing", "Enable the normal star-sim tracing path.", enableTracing);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        return 0;
    }

    NS_ABORT_MSG_IF(matrixFile.empty(), "MatrixFile is required");
    NS_ABORT_MSG_IF(portRateGbps <= 0.0, "PortRateGbps must be positive");

    const auto scenario = ns3::hb::LoadTrafficMatrixScenario(matrixFile);
    const uint32_t expectedPorts = ExpectedPortsForMatrixKind(matrixKind);
    NS_ABORT_MSG_IF(expectedPorts != 0 && scenario.numPorts != expectedPorts,
                    "MatrixKind " << matrixKind << " expects " << expectedPorts
                                  << " ports, but MatrixFile has " << scenario.numPorts);
    NS_ABORT_MSG_IF(scenario.epochs.empty(), "MatrixFile has no epochs");

    const Time simStart = Seconds(0);
    const Time simStop = scenario.epochs.back().stopTime + scenario.epochDuration;
    ns3::hb::MatrixStarSimHelper simHelper(simName, simStart, simStop);

    if (!topologyYaml.empty())
    {
        const auto topologyConfig = ns3::hb::LoadTopologyYaml(topologyYaml);
        NS_ABORT_MSG_IF(topologyConfig.topology.numHosts != scenario.numPorts,
                        "TopologyYaml numHosts must match MatrixFile num_ports");
        ApplyStarTopologyConfigWithRate(simHelper, topologyConfig, portRateGbps);
    }
    else
    {
        const DataRate portRate(RateToString(portRateGbps));
        simHelper.ConfigTopology(scenario.numPorts, portRate, portRate, MicroSeconds(linkDelayUs));
        simHelper.SetMTU(pktSize);
        simHelper.SetHostQueueDiscBytes(static_cast<uint64_t>(hostQueueMb) << 20);
    }

    simHelper.SetPktSize(pktSize);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetMatrixRateScale(matrixRateScale);
    simHelper.SetMeanOnTime(MicroSeconds(meanOnTimeUs));
    simHelper.SetParetoHurst(paretoHurst);
    ConfigBufferManagement(simHelper, bm, !topologyYaml.empty());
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
