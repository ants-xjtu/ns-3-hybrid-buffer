#include "../applications/ai-workload-generator.h"
#include "../applications/ai-workload-scenario.h"
#include "../helper/leaf-spine-sim-helper.h"
#include "../helper/topology-config.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;
using namespace ns3::hb;

namespace
{

constexpr uint32_t kDefaultNumSpines = 16;
constexpr uint32_t kDefaultNumLeafs = 16;
constexpr uint32_t kDefaultServersPerLeaf = 16;
constexpr uint64_t kDefaultMaxNodeRxBytes = 150ull * 1024ull * 1024ull;
constexpr uint32_t kPureSramBufferNum = 1u << 20;
const char* kDefaultTopologyYaml =
    "examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology100GLeafSpine16x16x16.yaml";

std::vector<std::vector<uint32_t>>
BuildStrideGroups(uint32_t numLeafs, uint32_t serversPerLeaf)
{
    NS_ABORT_MSG_IF(numLeafs == 0 || serversPerLeaf == 0,
                    "Stride grouping requires a non-empty leaf-spine topology");

    std::vector<std::vector<uint32_t>> groups(serversPerLeaf);
    for (uint32_t slot = 0; slot < serversPerLeaf; ++slot)
    {
        groups[slot].reserve(numLeafs);
        for (uint32_t leaf = 0; leaf < numLeafs; ++leaf)
        {
            groups[slot].push_back(leaf * serversPerLeaf + slot);
        }
    }
    return groups;
}

std::vector<std::vector<uint32_t>>
BuildContiguousGroups(uint32_t numHosts, uint32_t groupSize)
{
    NS_ABORT_MSG_IF(groupSize == 0 || (numHosts % groupSize) != 0,
                    "Group size must divide the total host count");

    std::vector<std::vector<uint32_t>> groups;
    for (uint32_t base = 0; base < numHosts; base += groupSize)
    {
        std::vector<uint32_t> group;
        group.reserve(groupSize);
        for (uint32_t offset = 0; offset < groupSize; ++offset)
        {
            group.push_back(base + offset);
        }
        groups.push_back(group);
    }
    return groups;
}

std::vector<std::vector<uint32_t>>
BuildLeafBalancedGroups(uint32_t numLeafs, uint32_t serversPerLeaf, uint32_t groupSize)
{
    NS_ABORT_MSG_IF(numLeafs == 0 || serversPerLeaf == 0,
                    "Leaf-balanced grouping requires a non-empty leaf-spine topology");
    NS_ABORT_MSG_IF(groupSize == 0 || (groupSize % numLeafs) != 0,
                    "Leaf-balanced group size must be a positive multiple of leaf count");

    const uint32_t serversPerLeafPerGroup = groupSize / numLeafs;
    NS_ABORT_MSG_IF(serversPerLeafPerGroup == 0,
                    "Leaf-balanced group size must cover at least one server per leaf");
    NS_ABORT_MSG_IF((serversPerLeaf % serversPerLeafPerGroup) != 0,
                    "Leaf-balanced servers per leaf per group must divide serversPerLeaf");

    const uint32_t numGroups = serversPerLeaf / serversPerLeafPerGroup;
    std::vector<std::vector<uint32_t>> groups;
    groups.reserve(numGroups);

    for (uint32_t groupIndex = 0; groupIndex < numGroups; ++groupIndex)
    {
        std::vector<uint32_t> group;
        group.reserve(groupSize);
        const uint32_t firstSlot = groupIndex * serversPerLeafPerGroup;
        for (uint32_t leaf = 0; leaf < numLeafs; ++leaf)
        {
            for (uint32_t offset = 0; offset < serversPerLeafPerGroup; ++offset)
            {
                group.push_back(leaf * serversPerLeaf + firstSlot + offset);
            }
        }
        groups.push_back(group);
    }

    return groups;
}

uint32_t
ParseGroupModeSize(const std::string& groupMode, const std::string& prefix)
{
    const std::string groupSizeText = groupMode.substr(prefix.size());
    NS_ABORT_MSG_IF(groupSizeText.empty(), "GroupMode requires a group size: " << groupMode);

    char* end = nullptr;
    const unsigned long groupSize = std::strtoul(groupSizeText.c_str(), &end, 10);
    NS_ABORT_MSG_IF(*end != '\0' || groupSize == 0 ||
                        groupSize > std::numeric_limits<uint32_t>::max(),
                    "Invalid GroupMode size: " << groupMode);
    return static_cast<uint32_t>(groupSize);
}

std::vector<std::vector<uint32_t>>
BuildGroups(const std::string& groupMode, uint32_t numLeafs, uint32_t serversPerLeaf)
{
    const uint32_t numHosts = numLeafs * serversPerLeaf;
    if (groupMode == "stride" || groupMode == "stride16")
    {
        return BuildStrideGroups(numLeafs, serversPerLeaf);
    }
    if (groupMode == "contiguous32")
    {
        return BuildContiguousGroups(numHosts, 32);
    }
    if (groupMode == "contiguous64")
    {
        return BuildContiguousGroups(numHosts, 64);
    }
    if (groupMode == "contiguous128")
    {
        return BuildContiguousGroups(numHosts, 128);
    }
    const std::string contiguousPrefix = "contiguous";
    if (groupMode.rfind(contiguousPrefix, 0) == 0)
    {
        return BuildContiguousGroups(numHosts, ParseGroupModeSize(groupMode, contiguousPrefix));
    }
    const std::string leafBalancedPrefix = "leaf-balanced";
    if (groupMode.rfind(leafBalancedPrefix, 0) == 0)
    {
        return BuildLeafBalancedGroups(numLeafs,
                                       serversPerLeaf,
                                       ParseGroupModeSize(groupMode, leafBalancedPrefix));
    }

    NS_ABORT_MSG("Unsupported GroupMode: " << groupMode);
}

uint64_t
ResolveRdmaWindowBytes(uint64_t requestedWindowBytes, LeafSpineSimHelper& simHelper)
{
    const uint64_t resolved = requestedWindowBytes == 0 ? simHelper.GetBdp() : requestedWindowBytes;
    NS_ABORT_MSG_IF(resolved > std::numeric_limits<uint32_t>::max(),
                    "RDMA window exceeds uint32_t range: " << resolved);
    return resolved;
}

std::vector<std::vector<std::vector<std::vector<uint64_t>>>>
BuildAllToAllMatrices(const std::vector<std::vector<uint32_t>>& groups,
                      uint32_t numRounds,
                      uint64_t maxNodeRxBytes)
{
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> perRoundGroupMatrices;
    perRoundGroupMatrices.reserve(numRounds);

    for (uint32_t round = 0; round < numRounds; ++round)
    {
        std::vector<std::vector<std::vector<uint64_t>>> groupMatrices;
        groupMatrices.reserve(groups.size());

        for (const auto& group : groups)
        {
            const uint32_t groupSize = group.size();
            NS_ABORT_MSG_IF(groupSize < 2, "AllToAll requires group size >= 2");

            std::vector<std::vector<uint64_t>> matrix(groupSize,
                                                      std::vector<uint64_t>(groupSize, 0));
            const uint64_t perSender = maxNodeRxBytes / (groupSize - 1);
            const uint64_t remainder = maxNodeRxBytes % (groupSize - 1);

            for (uint32_t dst = 0; dst < groupSize; ++dst)
            {
                bool remainderAssigned = false;
                for (uint32_t src = 0; src < groupSize; ++src)
                {
                    if (src == dst)
                    {
                        continue;
                    }
                    matrix[src][dst] = perSender;
                    if (!remainderAssigned)
                    {
                        matrix[src][dst] += remainder;
                        remainderAssigned = true;
                    }
                }
            }

            groupMatrices.push_back(matrix);
        }

        perRoundGroupMatrices.push_back(groupMatrices);
    }

    return perRoundGroupMatrices;
}

uint64_t
ResolveRingMessageSizeBytes(uint32_t groupSize, uint64_t maxNodeRxBytes)
{
    NS_ABORT_MSG_IF(groupSize < 2, "Ring requires group size >= 2");
    const uint64_t perNodeReceiveEvents = 2ull * (groupSize - 1);
    return std::max<uint64_t>(1, maxNodeRxBytes / perNodeReceiveEvents);
}

void
ConfigureBufferModel(LeafSpineSimHelper& simHelper,
                     const std::string& bm,
                     bool keepFixedConfig = false)
{
    TrafficManagerConfig leafConfig = simHelper.GetLeafConfig();
    TrafficManagerConfig spineConfig = simHelper.GetSpineConfig();

    if (strcasecmp(bm.c_str(), "dt-sram") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = kPureSramBufferNum;
            spineConfig.sramBufferNum = kPureSramBufferNum;
        }
    }
    else if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "themis") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::THEMIS;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::THEMIS;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        if (!keepFixedConfig)
        {
            leafConfig.sramBufferNum = 64 << 10;
            spineConfig.sramBufferNum = 64 << 10;
        }
    }
    else
    {
        NS_ABORT_MSG("Unsupported bm: " << bm);
    }

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
}

void
RunSelfTest()
{
    LeafSpineSimHelper simHelper("leaf-spine-ai-workload-selftest",
                                 MilliSeconds(0),
                                 MilliSeconds(1));
    simHelper.ConfigTopology(kDefaultNumSpines,
                             kDefaultNumLeafs,
                             kDefaultServersPerLeaf,
                             DataRate("100Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(1),
                             MicroSeconds(1));

    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(0, simHelper) != simHelper.GetBdp(),
                    "Expected default RDMA window to equal 1 BDP");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(4096, simHelper) != 4096,
                    "Expected explicit RDMA window override to be used");

    const auto stride16Groups = BuildGroups("stride", 16, 16);
    NS_ABORT_MSG_IF(stride16Groups.size() != 16 || stride16Groups[0].size() != 16,
                    "Expected 16x16x16 stride to build 16 groups of 16 hosts");
    NS_ABORT_MSG_IF(stride16Groups[0][0] != 0 || stride16Groups[0][1] != 16,
                    "Expected stride grouping to follow leaf slot layout");

    const auto stride8Groups = BuildGroups("stride", 8, 16);
    NS_ABORT_MSG_IF(stride8Groups.size() != 16 || stride8Groups[0].size() != 8,
                    "Expected 4x8x16 stride to build 16 groups of 8 hosts");

    const auto contiguous128Groups = BuildGroups("contiguous128", 16, 16);
    NS_ABORT_MSG_IF(contiguous128Groups.size() != 2 || contiguous128Groups[0].size() != 128,
                    "Expected contiguous128 to build two groups of 128 hosts");

    const auto leafBalanced16Groups = BuildGroups("leaf-balanced16", 16, 16);
    NS_ABORT_MSG_IF(leafBalanced16Groups.size() != 16 ||
                        leafBalanced16Groups[0].size() != 16,
                    "Expected leaf-balanced16 to build 16 groups of 16 hosts");
    NS_ABORT_MSG_IF(leafBalanced16Groups[0][0] != 0 || leafBalanced16Groups[0][1] != 16,
                    "Expected leaf-balanced16 to cover every leaf in slot order");

    const auto leafBalanced32Groups = BuildGroups("leaf-balanced32", 16, 16);
    NS_ABORT_MSG_IF(leafBalanced32Groups.size() != 8 || leafBalanced32Groups[0].size() != 32,
                    "Expected leaf-balanced32 to build 8 groups of 32 hosts");
    NS_ABORT_MSG_IF(leafBalanced32Groups[0][0] != 0 || leafBalanced32Groups[0][1] != 1 ||
                        leafBalanced32Groups[0][2] != 16 ||
                        leafBalanced32Groups[0][3] != 17,
                    "Expected leaf-balanced32 to take two servers from every leaf");

    const auto leafBalanced16In4x8x16Groups = BuildGroups("leaf-balanced16", 8, 16);
    NS_ABORT_MSG_IF(leafBalanced16In4x8x16Groups.size() != 8 ||
                        leafBalanced16In4x8x16Groups[0].size() != 16,
                    "Expected 4x8x16 leaf-balanced16 to build 8 groups of 16 hosts");

    const auto allToAllMatrices = BuildAllToAllMatrices(stride16Groups, 1, kDefaultMaxNodeRxBytes);
    uint64_t rxTotal = 0;
    for (uint32_t src = 0; src < allToAllMatrices[0][0].size(); ++src)
    {
        rxTotal += allToAllMatrices[0][0][src][0];
    }
    NS_ABORT_MSG_IF(rxTotal != kDefaultMaxNodeRxBytes,
                    "Expected all-to-all matrix to preserve the per-node receive target");

    NS_ABORT_MSG_IF(ResolveRingMessageSizeBytes(16, kDefaultMaxNodeRxBytes) * 30 !=
                        kDefaultMaxNodeRxBytes,
                    "Expected 16-node ring message sizing to preserve the receive target");
    NS_ABORT_MSG_IF(ResolveRingMessageSizeBytes(8, kDefaultMaxNodeRxBytes) == 0,
                    "Expected 8-node ring message sizing to be non-zero");

    ConfigureBufferModel(simHelper, "dt-sram");
    const TrafficManagerConfig& pureLeafConfig = simHelper.GetLeafConfig();
    NS_ABORT_MSG_IF(pureLeafConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected dt-sram to use SRAM_ONLY at leafs");
    NS_ABORT_MSG_IF(pureLeafConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected dt-sram to use DT at leafs");
    NS_ABORT_MSG_IF(pureLeafConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected dt-sram to use SRAM_ONLY admission at leafs");

    const TrafficManagerConfig& pureSpineConfig = simHelper.GetSpineConfig();
    NS_ABORT_MSG_IF(pureSpineConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected dt-sram to use SRAM_ONLY at spines");
    NS_ABORT_MSG_IF(pureSpineConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected dt-sram to use DT at spines");
    NS_ABORT_MSG_IF(pureSpineConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected dt-sram to use SRAM_ONLY admission at spines");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    bool selfTest = true;
    std::string simName = "leaf-spine-ai-workload";
    std::string workload = "alltoallv";
    std::string groupMode = "stride";
    std::string bm = "dt-sram";
    std::string outputDir = "";
    std::string jctOutputFile = "";
    std::string topologyYaml = kDefaultTopologyYaml;
    uint32_t numRounds = 1;
    uint64_t maxNodeRxBytes = kDefaultMaxNodeRxBytes;
    uint32_t stopTimeMs = 1000;
    uint32_t measureWindowUs = 1;
    uint32_t progressIntervalUs = 0;
    uint64_t rdmaWindowBytes = 0;
    uint32_t rdmaRtoUs = 40000;
    double allToAllVSkew = 0.8;
    std::string rdmaInitialRate = "";

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("Workload", "AI workload type: alltoall, alltoallv, or ring.", workload);
    cmd.AddValue("GroupMode",
                 "Host grouping mode: stride, stride16, contiguous<N>, or leaf-balanced<N>.",
                 groupMode);
    cmd.AddValue("bm", "Type of buffer management scheme.", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("JctOutputFile", "Explicit output path for the AI JCT CSV.", jctOutputFile);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("NumRounds", "Number of AI workload rounds.", numRounds);
    cmd.AddValue("MaxNodeRxBytes", "Target receive volume per node per round.", maxNodeRxBytes);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("ProgressIntervalUs",
                 "Print simulation progress every N microseconds. Set to 0 to disable.",
                 progressIntervalUs);
    cmd.AddValue("RdmaWindowBytes",
                 "RDMA window in bytes. Set to 0 to use exactly 1 BDP.",
                 rdmaWindowBytes);
    cmd.AddValue("RdmaRtoUs", "RDMA retransmission timeout in microseconds.", rdmaRtoUs);
    cmd.AddValue("AllToAllVSkew", "Zipfian skew parameter for AllToAllV.", allToAllVSkew);
    cmd.AddValue("RdmaInitialRate",
                 "Optional initial RDMA per-QP rate, for example 50Gbps. Empty keeps line rate.",
                 rdmaInitialRate);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    const Time startTime = MilliSeconds(0);
    const Time stopTime = MilliSeconds(stopTimeMs);
    LeafSpineSimHelper simHelper(simName, startTime, stopTime);

    uint32_t numLeafs = kDefaultNumLeafs;
    uint32_t serversPerLeaf = kDefaultServersPerLeaf;
    if (!topologyYaml.empty())
    {
        const auto topologyConfig = LoadTopologyYaml(topologyYaml);
        ApplyLeafSpineTopologyConfig(simHelper, topologyConfig);
        numLeafs = topologyConfig.topology.numLeaves;
        serversPerLeaf = topologyConfig.topology.serversPerLeaf;
    }
    else
    {
        simHelper.ConfigTopology(kDefaultNumSpines,
                                 kDefaultNumLeafs,
                                 kDefaultServersPerLeaf,
                                 DataRate("100Gbps"),
                                 DataRate("100Gbps"),
                                 MicroSeconds(10),
                                 MicroSeconds(10));
    }

    const auto groups = BuildGroups(groupMode, numLeafs, serversPerLeaf);

    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetEnableFlowMonitor(false);
    if (progressIntervalUs > 0)
    {
        simHelper.SetProgressInterval(MicroSeconds(progressIntervalUs));
    }
    ConfigureBufferModel(simHelper, bm, !topologyYaml.empty());
    simHelper.SetRdmaWindow(
        static_cast<uint32_t>(ResolveRdmaWindowBytes(rdmaWindowBytes, simHelper)));
    simHelper.SetRdmaRto(MicroSeconds(rdmaRtoUs));

    if (!jctOutputFile.empty())
    {
        simHelper.SetAiWorkloadJctOutputFile(jctOutputFile);
    }
    if (!rdmaInitialRate.empty())
    {
        simHelper.SetRdmaInitialRate(DataRate(rdmaInitialRate));
    }

    if (workload == "alltoall")
    {
        simHelper.SetAiWorkloadScenario(BuildAiWorkloadScenarioFromMatrices(
            AiWorkloadType::AllToAll,
            groups,
            BuildAllToAllMatrices(groups, numRounds, maxNodeRxBytes)));
    }
    else if (workload == "alltoallv")
    {
        AiWorkloadConfig cfg;
        cfg.workloadType = AiWorkloadType::AllToAllV;
        cfg.patternType = AiPatternType::ZipfianIncast;
        cfg.numRounds = numRounds;
        cfg.groups = groups;
        cfg.zipfianIncast.alpha = allToAllVSkew;
        cfg.zipfianIncast.baseSizeBytes = maxNodeRxBytes;
        simHelper.SetAiWorkloadConfig(cfg);
    }
    else if (workload == "ring")
    {
        AiWorkloadScenario ringScenario;
        ringScenario.workloadType = AiWorkloadType::RingAllReduce;
        ringScenario.groups = groups;
        ringScenario.collective.messageSizeBytes =
            ResolveRingMessageSizeBytes(groups.front().size(), maxNodeRxBytes);
        for (uint32_t round = 0; round < numRounds; ++round)
        {
            ringScenario.rounds.push_back({round, {}});
        }
        simHelper.SetAiWorkloadScenario(ringScenario);
    }
    else
    {
        NS_ABORT_MSG("Unsupported workload type: " << workload);
    }

    simHelper.EnableGlobalStatsTracing();
    simHelper.Run();

    const std::string fctPath = !outputDir.empty()
                                    ? (outputDir + "/rdma/rdma-fct-" + simName + ".csv")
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
