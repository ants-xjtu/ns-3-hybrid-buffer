#include "../applications/ai-workload-generator.h"
#include "../applications/ai-workload-scenario.h"
#include "../helper/leaf-spine-sim-helper.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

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

constexpr uint32_t kNumSpines = 16;
constexpr uint32_t kNumLeafs = 16;
constexpr uint32_t kNumServersPerLeaf = 16;
constexpr uint32_t kNumHosts = kNumLeafs * kNumServersPerLeaf;
constexpr uint64_t kDefaultMaxNodeRxBytes = 150ull * 1024ull * 1024ull;
constexpr uint32_t kPureSramBufferNum = 1u << 20;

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

std::vector<std::vector<uint32_t>>
BuildContiguousGroups(uint32_t groupSize)
{
    NS_ABORT_MSG_IF(groupSize == 0 || (kNumHosts % groupSize) != 0,
                    "Group size must divide the total host count");

    std::vector<std::vector<uint32_t>> groups;
    for (uint32_t base = 0; base < kNumHosts; base += groupSize)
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
BuildGroups(const std::string& groupMode)
{
    if (groupMode == "stride16")
    {
        return BuildStride16Groups();
    }
    if (groupMode == "contiguous32")
    {
        return BuildContiguousGroups(32);
    }
    if (groupMode == "contiguous64")
    {
        return BuildContiguousGroups(64);
    }
    if (groupMode == "contiguous128")
    {
        return BuildContiguousGroups(128);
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

            std::vector<std::vector<uint64_t>> matrix(groupSize, std::vector<uint64_t>(groupSize, 0));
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
    NS_ABORT_MSG_IF((maxNodeRxBytes % perNodeReceiveEvents) != 0,
                    "MaxNodeRxBytes must be divisible by 2*(groupSize-1) for ring");
    return maxNodeRxBytes / perNodeReceiveEvents;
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
}

void
ConfigureBufferModel(LeafSpineSimHelper& simHelper, const std::string& bm)
{
    TrafficManagerConfig leafConfig = simHelper.GetLeafConfig();
    TrafficManagerConfig spineConfig = simHelper.GetSpineConfig();

    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
}

void
RunSelfTest()
{
    LeafSpineSimHelper simHelper("leaf-spine-ai-workload-16x16x16-selftest",
                                 MilliSeconds(0),
                                 MilliSeconds(1));
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             DataRate("100Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(1),
                             MicroSeconds(1));

    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(0, simHelper) != simHelper.GetBdp(),
                    "Expected default RDMA window to equal 1 BDP");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(4096, simHelper) != 4096,
                    "Expected explicit RDMA window override to be used");

    const auto stride16Groups = BuildGroups("stride16");
    NS_ABORT_MSG_IF(stride16Groups.size() != 16 || stride16Groups[0].size() != 16,
                    "Expected stride16 to build 16 groups of 16 hosts");
    NS_ABORT_MSG_IF(stride16Groups[0][0] != 0 || stride16Groups[0][1] != 16,
                    "Expected stride16 grouping to follow leaf slot layout");

    const auto contiguous128Groups = BuildGroups("contiguous128");
    NS_ABORT_MSG_IF(contiguous128Groups.size() != 2 || contiguous128Groups[0].size() != 128,
                    "Expected contiguous128 to build two groups of 128 hosts");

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
                    "Expected ring message sizing to preserve the per-node receive target");

    ConfigurePureSramDt(simHelper);
    const TrafficManagerConfig& pureLeafConfig = simHelper.GetLeafConfig();
    NS_ABORT_MSG_IF(pureLeafConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected ConfigurePureSramDt to use SRAM_ONLY at leafs");
    NS_ABORT_MSG_IF(pureLeafConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected ConfigurePureSramDt to use DT at leafs");
    NS_ABORT_MSG_IF(pureLeafConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected ConfigurePureSramDt to use SRAM_ONLY admission at leafs");
    NS_ABORT_MSG_IF(pureLeafConfig.sramBufferNum != kPureSramBufferNum,
                    "Expected ConfigurePureSramDt to use 256MiB of SRAM at leafs");

    const TrafficManagerConfig& pureSpineConfig = simHelper.GetSpineConfig();
    NS_ABORT_MSG_IF(pureSpineConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected ConfigurePureSramDt to use SRAM_ONLY at spines");
    NS_ABORT_MSG_IF(pureSpineConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected ConfigurePureSramDt to use DT at spines");
    NS_ABORT_MSG_IF(pureSpineConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected ConfigurePureSramDt to use SRAM_ONLY admission at spines");
    NS_ABORT_MSG_IF(pureSpineConfig.sramBufferNum != kPureSramBufferNum,
                    "Expected ConfigurePureSramDt to use 256MiB of SRAM at spines");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    bool selfTest = true;
    std::string simName = "leaf-spine-ai-workload-16x16x16";
    std::string workload = "alltoall";
    std::string groupMode = "stride16";
    std::string bm = "DT";
    std::string outputDir = "";
    std::string jctOutputFile = "";
    uint32_t numRounds = 1;
    uint64_t maxNodeRxBytes = kDefaultMaxNodeRxBytes;
    uint32_t stopTimeMs = 1000;
    uint32_t linkDelayUs = 10;
    bool pureSramDt = true;
    uint32_t measureWindowUs = 1;
    uint32_t progressIntervalUs = 0;
    uint64_t rdmaWindowBytes = 0;
    double allToAllVSkew = 0.8;
    std::string rdmaInitialRate = "";

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("Workload", "AI workload type: alltoall, alltoallv, or ring.", workload);
    cmd.AddValue("GroupMode", "Host grouping mode: stride16, contiguous32, contiguous64, contiguous128.", groupMode);
    cmd.AddValue("bm", "Type of buffer management scheme.", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("JctOutputFile", "Explicit output path for the AI JCT CSV.", jctOutputFile);
    cmd.AddValue("NumRounds", "Number of AI workload rounds.", numRounds);
    cmd.AddValue("MaxNodeRxBytes", "Target receive volume per node per round.", maxNodeRxBytes);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("LinkDelayUs",
                 "Leaf-spine link delay in microseconds. Use 10 for the pure-SRAM 10us setup.",
                 linkDelayUs);
    cmd.AddValue("PureSramDt",
                 "Enable the dedicated pure-SRAM DT configuration while keeping bm parsing unchanged.",
                 pureSramDt);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("ProgressIntervalUs",
                 "Print simulation progress every N microseconds. Set to 0 to disable.",
                 progressIntervalUs);
    cmd.AddValue("RdmaWindowBytes",
                 "RDMA window in bytes. Set to 0 to use exactly 1 BDP.",
                 rdmaWindowBytes);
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

    const auto groups = BuildGroups(groupMode);
    const Time startTime = MilliSeconds(0);
    const Time stopTime = MilliSeconds(stopTimeMs);
    const Time linkDelay = MicroSeconds(linkDelayUs);
    const DataRate coreLinkCapacity("100Gbps");
    const DataRate edgeLinkCapacity("100Gbps");

    LeafSpineSimHelper simHelper(simName, startTime, stopTime);
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             coreLinkCapacity,
                             edgeLinkCapacity,
                             linkDelay,
                             linkDelay);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetEnableFlowMonitor(false);
    if (progressIntervalUs > 0)
    {
        simHelper.SetProgressInterval(MicroSeconds(progressIntervalUs));
    }
    simHelper.SetMTU(1500);
    if (pureSramDt)
    {
        NS_ABORT_MSG_IF(strcasecmp(bm.c_str(), "dt-evict") != 0,
                        "PureSramDt expects bm=dt-evict");
        ConfigurePureSramDt(simHelper);
    }
    else
    {
        ConfigureBufferModel(simHelper, bm);
    }
    simHelper.SetRdmaWindow(static_cast<uint32_t>(ResolveRdmaWindowBytes(rdmaWindowBytes, simHelper)));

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
        simHelper.SetAiWorkloadScenario(
            BuildAiWorkloadScenarioFromMatrices(AiWorkloadType::AllToAll,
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
    // simHelper.EnablePortThroughputTracing(MicroSeconds(measureWindowUs));
    // simHelper.EnableSramThroughputTracing(MicroSeconds(measureWindowUs));
    // simHelper.EnableSramBufferUsageTracing();
    
    // simHelper.EnableWBufferThroughputTracing(MicroSeconds(measureWindowUs));
    // simHelper.EnableWriteBufferUsageTracing();
    
    // simHelper.EnableHbmThroughputTracing(MicroSeconds(measureWindowUs));
    // simHelper.EnableDramBufferUsageTracing();
    
    // simHelper.EnablePacketArrivalTracing();
    // simHelper.EnableVOQUsageTracing();

    simHelper.Run();

    const std::string fctPath =
        !outputDir.empty() ? (outputDir + "/rdma/rdma-fct-" + simName + ".csv")
                           : ("rdma-fct-" + simName + ".csv");
    std::ifstream fctInput(fctPath);
    NS_ABORT_MSG_IF(!fctInput.is_open(), "Expected RDMA FCT trace file to exist");

    const std::string expectedJctPath =
        !jctOutputFile.empty() ? jctOutputFile : ("ai-jct-" + simName + ".csv");
    std::ifstream jctInput(expectedJctPath);
    NS_ABORT_MSG_IF(!jctInput.is_open(), "Expected AI JCT trace file " << expectedJctPath << " to exist");

    return 0;
}
