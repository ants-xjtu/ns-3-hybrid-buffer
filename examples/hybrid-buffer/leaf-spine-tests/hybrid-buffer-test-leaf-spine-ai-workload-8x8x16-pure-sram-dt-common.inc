#ifndef HB_PURE_SRAM_DT_DEFAULT_SIM_NAME
#error "HB_PURE_SRAM_DT_DEFAULT_SIM_NAME must be defined before including this file."
#endif

#ifndef HB_PURE_SRAM_DT_DEFAULT_MAX_NODE_RX_BYTES
#error "HB_PURE_SRAM_DT_DEFAULT_MAX_NODE_RX_BYTES must be defined before including this file."
#endif

#include "../applications/ai-workload-generator.h"
#include "../helper/leaf-spine-sim-helper.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

using namespace ns3;
using namespace ns3::hb;

namespace
{

constexpr uint32_t kNumSpines = 4;
constexpr uint32_t kNumLeafs = 8;
constexpr uint32_t kNumServersPerLeaf = 16;
constexpr uint32_t kNumHosts = kNumLeafs * kNumServersPerLeaf;
constexpr uint64_t kDefaultMaxNodeRxBytes = HB_PURE_SRAM_DT_DEFAULT_MAX_NODE_RX_BYTES;
constexpr uint32_t kPureSramBufferNum = 1u << 20;
constexpr uint64_t kLeafDownlinkEgressBufferSizeBytes = 32ull * 1024ull;
constexpr uint64_t kFabricEgressBufferSizeBytes = 128ull * 1024ull;

std::vector<std::vector<uint32_t>>
BuildStride16Groups()
{
    std::vector<std::vector<uint32_t>> groups(kNumServersPerLeaf);
    for (uint32_t slot = 0; slot < kNumServersPerLeaf; ++slot)
    {
        groups[slot].reserve(kNumLeafs);
        for (uint32_t leaf = 0; leaf < kNumLeafs; ++leaf)
        {
            groups[slot].push_back(leaf * kNumServersPerLeaf + slot);
        }
    }
    return groups;
}

uint64_t
ResolveRdmaWindowBytes(uint64_t requestedWindowBytes, LeafSpineSimHelper& simHelper)
{
    const uint64_t resolved = requestedWindowBytes == 0 ? simHelper.GetBdp() : requestedWindowBytes;
    NS_ABORT_MSG_IF(resolved > std::numeric_limits<uint32_t>::max(),
                    "RDMA window exceeds uint32_t range: " << resolved);
    return resolved;
}

void
ConfigurePureSramDt(LeafSpineSimHelper& simHelper)
{
    TrafficManagerConfig leafConfig = simHelper.GetLeafConfig();
    TrafficManagerConfig spineConfig = simHelper.GetSpineConfig();

    leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
    spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
    leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
    spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
    leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
    spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
    leafConfig.sramBufferNum = kPureSramBufferNum;
    spineConfig.sramBufferNum = kPureSramBufferNum;

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
    simHelper.SetLeafDownlinkEgressBufferSize(kLeafDownlinkEgressBufferSizeBytes);
    simHelper.SetLeafUplinkEgressBufferSize(kFabricEgressBufferSizeBytes);
    simHelper.SetSpineEgressBufferSize(kFabricEgressBufferSizeBytes);
}

class LeafSpineSimHelperInspector : public LeafSpineSimHelper
{
  public:
    using LeafSpineSimHelper::LeafSpineSimHelper;

    uint64_t
    GetResolvedLeafQueueSizeBytes(uint32_t portId) const
    {
        return ResolveLeafPortQueueSize(portId).GetValue();
    }

    uint64_t
    GetResolvedSpineQueueSizeBytes(uint32_t portId) const
    {
        return ResolveSpinePortQueueSize(portId).GetValue();
    }

    uint64_t
    GetResolvedLeafEgressBufferSizeBytes(uint32_t portId) const
    {
        return ResolveLeafPortEgressBufferSizeBytes(portId);
    }

    uint64_t
    GetResolvedSpineEgressBufferSizeBytes(uint32_t portId) const
    {
        return ResolveSpinePortEgressBufferSizeBytes(portId);
    }
};

void
RunSelfTest()
{
    const auto groups = BuildStride16Groups();
    NS_ABORT_MSG_IF(groups.size() != kNumServersPerLeaf,
                    "Expected one group per server slot");
    NS_ABORT_MSG_IF(groups[0].size() != kNumLeafs,
                    "Expected stride16 groups to span all leafs");
    NS_ABORT_MSG_IF(groups[0].front() != 0 || groups[0][1] != kNumServersPerLeaf ||
                        groups[0].back() != ((kNumLeafs - 1) * kNumServersPerLeaf),
                    "Expected group 0 to follow stride16 leaf-slot layout");
    NS_ABORT_MSG_IF(groups.back().front() != (kNumServersPerLeaf - 1) ||
                        groups.back().back() != (kNumHosts - 1),
                    "Expected last group to map the final server slot across leafs");

    LeafSpineSimHelperInspector simHelper(std::string(HB_PURE_SRAM_DT_DEFAULT_SIM_NAME) + "-selftest",
                                          MilliSeconds(0),
                                          MilliSeconds(1));
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             DataRate("400Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(1),
                             MicroSeconds(1));
    ConfigurePureSramDt(simHelper);

    NS_ABORT_MSG_IF(simHelper.GetSpineCount() != kNumSpines, "Expected four spines");
    NS_ABORT_MSG_IF(simHelper.GetLeafCount() != kNumLeafs, "Expected eight leafs");
    NS_ABORT_MSG_IF(simHelper.GetServerCount() != kNumHosts, "Expected 128 servers");
    NS_ABORT_MSG_IF(std::abs(simHelper.GetOversubscriptionRatio() - 1.0) > 1e-12,
                    "Expected a non-oversubscribed fabric");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(0, simHelper) != simHelper.GetBdp(),
                    "Expected the default RDMA window to equal one BDP");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(4096, simHelper) != 4096,
                    "Expected explicit RDMA window overrides to be preserved");

    const TrafficManagerConfig& leafConfig = simHelper.GetLeafConfig();
    NS_ABORT_MSG_IF(leafConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected leaf switches to use SRAM_ONLY");
    NS_ABORT_MSG_IF(leafConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected leaf switches to use DT admission");
    NS_ABORT_MSG_IF(leafConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected leaf switches to use SRAM_ONLY admission");
    NS_ABORT_MSG_IF(leafConfig.sramBufferNum != kPureSramBufferNum,
                    "Expected leaf switches to use 256MiB of SRAM");

    const TrafficManagerConfig& spineConfig = simHelper.GetSpineConfig();
    NS_ABORT_MSG_IF(spineConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected spine switches to use SRAM_ONLY");
    NS_ABORT_MSG_IF(spineConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected spine switches to use DT admission");
    NS_ABORT_MSG_IF(spineConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected spine switches to use SRAM_ONLY admission");
    NS_ABORT_MSG_IF(spineConfig.sramBufferNum != kPureSramBufferNum,
                    "Expected spine switches to use 256MiB of SRAM");

    NS_ABORT_MSG_IF(simHelper.GetResolvedLeafQueueSizeBytes(0) !=
                        kLeafDownlinkEgressBufferSizeBytes,
                    "Expected leaf downlink qdisc size to be 32KB");
    NS_ABORT_MSG_IF(simHelper.GetResolvedLeafEgressBufferSizeBytes(0) !=
                        kLeafDownlinkEgressBufferSizeBytes,
                    "Expected leaf downlink OQ size to be 32KB");
    NS_ABORT_MSG_IF(simHelper.GetResolvedLeafQueueSizeBytes(kNumServersPerLeaf) !=
                        kFabricEgressBufferSizeBytes,
                    "Expected leaf uplink qdisc size to be 128KB");
    NS_ABORT_MSG_IF(simHelper.GetResolvedLeafEgressBufferSizeBytes(kNumServersPerLeaf) !=
                        kFabricEgressBufferSizeBytes,
                    "Expected leaf uplink OQ size to be 128KB");
    NS_ABORT_MSG_IF(simHelper.GetResolvedSpineQueueSizeBytes(0) !=
                        kFabricEgressBufferSizeBytes,
                    "Expected spine qdisc size to be 128KB");
    NS_ABORT_MSG_IF(simHelper.GetResolvedSpineEgressBufferSizeBytes(0) !=
                        kFabricEgressBufferSizeBytes,
                    "Expected spine OQ size to be 128KB");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    bool selfTest = true;
    std::string simName = HB_PURE_SRAM_DT_DEFAULT_SIM_NAME;
    std::string outputDir = "";
    std::string jctOutputFile = "";
    uint32_t numRounds = 1;
    uint64_t maxNodeRxBytes = kDefaultMaxNodeRxBytes;
    uint32_t stopTimeMs = 1000;
    uint32_t measureWindowUs = 10;
    uint32_t progressIntervalUs = 0;
    uint64_t rdmaWindowBytes = 0;
    double allToAllVSkew = 0.8;
    std::string rdmaInitialRate = "";

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for generated traces.", simName);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("JctOutputFile", "Explicit output path for the AI JCT CSV.", jctOutputFile);
    cmd.AddValue("NumRounds", "Number of AI workload rounds.", numRounds);
    cmd.AddValue("MaxNodeRxBytes", "Target receive volume per node per round.", maxNodeRxBytes);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("ProgressIntervalUs",
                 "Print simulation progress every N microseconds. Set to 0 to disable.",
                 progressIntervalUs);
    cmd.AddValue("RdmaWindowBytes",
                 "RDMA window in bytes. Set to 0 to use exactly one BDP.",
                 rdmaWindowBytes);
    cmd.AddValue("AllToAllVSkew", "Zipfian skew parameter for AllToAllV.", allToAllVSkew);
    cmd.AddValue("RdmaInitialRate",
                 "Optional initial RDMA per-QP rate, for example 100Gbps. Empty keeps line rate.",
                 rdmaInitialRate);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    const auto groups = BuildStride16Groups();
    LeafSpineSimHelper simHelper(simName, MilliSeconds(0), MilliSeconds(stopTimeMs));
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             DataRate("400Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(10),
                             MicroSeconds(10));
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
        if (jctOutputFile.empty())
        {
            jctOutputFile = outputDir + "/ai-jct-" + simName + ".csv";
        }
    }
    simHelper.SetEnableFlowMonitor(false);
    if (progressIntervalUs > 0)
    {
        simHelper.SetProgressInterval(MicroSeconds(progressIntervalUs));
    }
    simHelper.SetMTU(1500);
    ConfigurePureSramDt(simHelper);
    simHelper.SetRdmaRto(MilliSeconds(100));
    simHelper.SetRdmaWindow(static_cast<uint32_t>(ResolveRdmaWindowBytes(rdmaWindowBytes, simHelper)));

    if (!jctOutputFile.empty())
    {
        simHelper.SetAiWorkloadJctOutputFile(jctOutputFile);
    }
    if (!rdmaInitialRate.empty())
    {
        simHelper.SetRdmaInitialRate(DataRate(rdmaInitialRate));
    }

    AiWorkloadConfig cfg;
    cfg.workloadType = AiWorkloadType::AllToAllV;
    cfg.patternType = AiPatternType::ZipfianIncast;
    cfg.numRounds = numRounds;
    cfg.groups = groups;
    cfg.zipfianIncast.alpha = allToAllVSkew;
    cfg.zipfianIncast.baseSizeBytes = maxNodeRxBytes;
    simHelper.SetAiWorkloadConfig(cfg);

    simHelper.EnableGlobalStatsTracing();

    simHelper.Run();

    const std::string fctPath =
        !outputDir.empty() ? (outputDir + "/rdma/rdma-fct-" + simName + ".csv")
                           : ("rdma-fct-" + simName + ".csv");
    std::ifstream fctInput(fctPath);
    NS_ABORT_MSG_IF(!fctInput.is_open(), "Expected RDMA FCT trace file " << fctPath << " to exist");

    const std::string expectedJctPath =
        !jctOutputFile.empty() ? jctOutputFile : ("ai-jct-" + simName + ".csv");
    std::ifstream jctInput(expectedJctPath);
    NS_ABORT_MSG_IF(!jctInput.is_open(),
                    "Expected AI JCT trace file " << expectedJctPath << " to exist");

    return 0;
}
