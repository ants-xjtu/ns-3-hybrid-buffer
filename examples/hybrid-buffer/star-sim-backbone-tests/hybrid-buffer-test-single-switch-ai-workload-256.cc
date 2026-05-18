#include "../applications/ai-workload-generator.h"
#include "../applications/ai-workload-helper.h"
#include "../applications/ai-workload-scenario.h"
#include "../helper/ai-workload-star-sim-helper.h"
#include "../helper/topology-config.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

#include <fstream>
#include <string>
#include <strings.h>
#include <vector>

using namespace ns3;
using namespace ns3::hb;

namespace
{

constexpr uint32_t kDefaultNumHosts = 256;
constexpr uint64_t kDefaultMaxNodeRxBytes = 150ull * 1024ull * 1024ull;

std::vector<std::vector<uint32_t>>
BuildSingleGroup(uint32_t numHosts)
{
    std::vector<uint32_t> group;
    group.reserve(numHosts);
    for (uint32_t host = 0; host < numHosts; ++host)
    {
        group.push_back(host);
    }
    return {group};
}

std::vector<std::vector<std::vector<std::vector<uint64_t>>>>
BuildUniformMatrices(uint32_t numRounds, uint32_t numHosts, uint64_t messageSizeBytes)
{
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> perRoundGroupMatrices;
    perRoundGroupMatrices.reserve(numRounds);
    for (uint32_t round = 0; round < numRounds; ++round)
    {
        std::vector<std::vector<uint64_t>> matrix(numHosts, std::vector<uint64_t>(numHosts, 0));
        for (uint32_t src = 0; src < numHosts; ++src)
        {
            for (uint32_t dst = 0; dst < numHosts; ++dst)
            {
                if (src != dst)
                {
                    matrix[src][dst] = messageSizeBytes;
                }
            }
        }
        perRoundGroupMatrices.push_back({matrix});
    }
    return perRoundGroupMatrices;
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
ConfigureBufferManagement(AiWorkloadStarSimHelper& simHelper,
                          const std::string& bm,
                          bool keepFixedConfig = false)
{
    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        if (!keepFixedConfig)
        {
            simHelper.SetSramBufferNum(64 << 10);
        }
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        if (!keepFixedConfig)
        {
            simHelper.SetSramBufferNum(64 << 10);
        }
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::OCCAMY);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        if (!keepFixedConfig)
        {
            simHelper.SetSramBufferNum(64 << 10);
        }
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::PUSHOUT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        if (!keepFixedConfig)
        {
            simHelper.SetSramBufferNum(64 << 10);
        }
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        if (!keepFixedConfig)
        {
            simHelper.SetSramBufferNum(64 << 10);
        }
    }
    else
    {
        NS_ABORT_MSG("Unsupported buffer model: " << bm);
    }
}

void
RunScenarioValidationSelfTest()
{
    AiWorkloadScenario valid;
    valid.workloadType = AiWorkloadType::AllToAllV;
    valid.groups = {{0, 1, 2}};
    valid.rounds = {{
        0,
        {{{0, 10, 20}, {30, 0, 40}, {50, 60, 0}}},
    }};

    ValidateAiWorkloadScenario(valid);

    AiWorkloadConfig cfg;
    cfg.workloadType = AiWorkloadType::AllToAllV;
    cfg.patternType = AiPatternType::ZipfianIncast;
    cfg.numRounds = 2;
    cfg.groups = {{0, 1, 2, 3}};
    cfg.zipfianIncast.alpha = 0.8;
    cfg.zipfianIncast.baseSizeBytes = 1000;

    const AiWorkloadScenario generated = GenerateAiWorkloadScenario(cfg);
    NS_ABORT_MSG_IF(generated.rounds.size() != 2, "Expected two generated rounds");
    NS_ABORT_MSG_IF(generated.rounds[0].groupMatrices.size() != 1, "Expected one generated group matrix");
    NS_ABORT_MSG_IF(generated.rounds[0].groupMatrices[0][0][0] != 0, "Expected zero diagonal");

    uint64_t hottestReceiverTotal = 0;
    for (uint32_t src = 0; src < 4; ++src)
    {
        hottestReceiverTotal += generated.rounds[0].groupMatrices[0][src][0];
    }
    NS_ABORT_MSG_IF(hottestReceiverTotal != 1000,
                    "Expected hottest receiver total to match baseSizeBytes");

    AiWorkloadHelper helper;
    helper.SetConfig(cfg);
    const AiWorkloadScenario normalized = helper.ResolveScenario();
    NS_ABORT_MSG_IF(normalized.rounds.empty(), "Expected helper to normalize config into a scenario");

    AiWorkloadScenario treeScenario;
    treeScenario.workloadType = AiWorkloadType::TreeAllReduce;
    treeScenario.groups = {{0, 1, 2, 3}};
    treeScenario.collective.messageSizeBytes = 1024;
    treeScenario.rounds = {{
        0,
        {{{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}}},
    }};
    ValidateAiWorkloadScenario(treeScenario);
}

void
RunSelfTest()
{
    RunScenarioValidationSelfTest();

    const auto groups = BuildSingleGroup(kDefaultNumHosts);
    NS_ABORT_MSG_IF(groups.size() != 1, "Expected exactly one host group");
    NS_ABORT_MSG_IF(groups[0].size() != kDefaultNumHosts, "Expected one 256-host group");
    NS_ABORT_MSG_IF(groups[0].front() != 0 || groups[0].back() != (kDefaultNumHosts - 1),
                    "Expected host ids [0..255]");

    AiWorkloadStarSimHelper windowHelper("single-switch-ai-workload-256-selftest",
                                         MilliSeconds(0),
                                         MilliSeconds(1));
    windowHelper.ConfigTopology(kDefaultNumHosts,
                                DataRate("100Gbps"),
                                DataRate("100Gbps"),
                                MicroSeconds(1));
    NS_ABORT_MSG_IF(windowHelper.GetResolvedRdmaWindowForTest(0) != windowHelper.GetBdp(),
                    "Expected zero requested window to resolve to 1 BDP");
    NS_ABORT_MSG_IF(windowHelper.GetResolvedRdmaWindowForTest(4096) != 4096,
                    "Expected explicit RDMA window override to be preserved");

    const auto allToAllMatrices = BuildAllToAllMatrices(BuildSingleGroup(4), 1, kDefaultMaxNodeRxBytes);
    uint64_t rxTotal = 0;
    for (uint32_t src = 0; src < allToAllMatrices[0][0].size(); ++src)
    {
        rxTotal += allToAllMatrices[0][0][src][0];
    }
    NS_ABORT_MSG_IF(rxTotal != kDefaultMaxNodeRxBytes,
                    "Expected all-to-all matrix to preserve the per-node receive target");
    NS_ABORT_MSG_IF(ResolveRingMessageSizeBytes(4, kDefaultMaxNodeRxBytes) * 6 !=
                        kDefaultMaxNodeRxBytes,
                    "Expected ring message sizing to preserve the per-node receive target");

    const std::string simName = "single-switch-ai-workload-256-selftest-run";
    AiWorkloadStarSimHelper simHelper(simName, MilliSeconds(0), MilliSeconds(5));
    simHelper.ConfigTopology(4, DataRate("100Gbps"), DataRate("100Gbps"), MicroSeconds(1));
    simHelper.SetEnableFlowMonitor(false);
    ConfigureBufferManagement(simHelper, "dt-evict");

    AiWorkloadScenario scenario;
    scenario.workloadType = AiWorkloadType::AllToAll;
    scenario.groups = BuildSingleGroup(4);
    scenario.rounds = {{
        0,
        {{{0, 1024, 1024, 1024},
          {1024, 0, 1024, 1024},
          {1024, 1024, 0, 1024},
          {1024, 1024, 1024, 0}}},
    }};
    simHelper.SetAiWorkloadScenario(scenario);
    simHelper.Run();

    std::ifstream fctInput("rdma-fct-" + simName + ".csv");
    NS_ABORT_MSG_IF(!fctInput.is_open(), "Expected RDMA FCT trace file to exist");

    std::ifstream jctInput("ai-jct-" + simName + ".csv");
    NS_ABORT_MSG_IF(!jctInput.is_open(), "Expected AI JCT trace file to exist");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    bool selfTest = true;
    std::string simName = "single-switch-ai-workload-256";
    std::string workload = "alltoallv";
    std::string bm = "dt-evict";
    std::string outputDir = "";
    std::string topologyYaml = "";
    uint32_t numRounds = 1;
    uint32_t numHosts = kDefaultNumHosts;
    uint64_t messageSizeBytes = 1024;
    uint64_t maxNodeRxBytes = kDefaultMaxNodeRxBytes;
    uint32_t stopTimeMs = 200;
    uint32_t rdmaWindowBytes = 0;
    std::string rdmaInitialRate = "";
    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run AI workload helper self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("Workload", "AI workload type: alltoall, alltoallv, ring, or tree.", workload);
    cmd.AddValue("bm", "Buffer model: dt-evict, bbm, occamy, dt-spill.", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("NumRounds", "Number of AI workload rounds to run.", numRounds);
    cmd.AddValue("NumHosts", "Number of hosts attached to the single switch.", numHosts);
    cmd.AddValue("MessageSizeBytes", "Message size in bytes for the selected workload.", messageSizeBytes);
    cmd.AddValue("MaxNodeRxBytes", "Target receive volume per node per round.", maxNodeRxBytes);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("RdmaWindowBytes",
                 "RDMA window in bytes. Set to 0 to keep the helper default.",
                 rdmaWindowBytes);
    cmd.AddValue("RdmaInitialRate",
                 "Optional initial RDMA per-QP rate, for example 1Gbps. Empty keeps line rate.",
                 rdmaInitialRate);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    NS_ABORT_MSG_IF(numHosts == 0, "NumHosts must be > 0");

    const auto groups = BuildSingleGroup(numHosts);
    AiWorkloadStarSimHelper simHelper(simName, MilliSeconds(0), MilliSeconds(stopTimeMs));
    if (!topologyYaml.empty())
    {
        NS_ABORT_MSG_IF(numHosts != kDefaultNumHosts,
                        "NumHosts conflicts with TopologyYaml; use a different topology YAML");
        ApplyStarTopologyConfig(simHelper, LoadTopologyYaml(topologyYaml));
    }
    else
    {
        simHelper.ConfigTopology(numHosts,
                                 DataRate("100Gbps"),
                                 DataRate("100Gbps"),
                                 MicroSeconds(1));
    }
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
        simHelper.SetAiWorkloadJctOutputFile("ai-jct-" + simName + ".csv");
    }
    simHelper.SetEnableFlowMonitor(false);
    simHelper.SetRdmaWindow(rdmaWindowBytes);
    if (!rdmaInitialRate.empty())
    {
        simHelper.SetRdmaInitialRate(DataRate(rdmaInitialRate));
    }
    ConfigureBufferManagement(simHelper, bm, !topologyYaml.empty());

    if (workload == "alltoall")
    {
        const auto matrices = BuildUniformMatrices(numRounds, numHosts, messageSizeBytes);
        simHelper.SetAiWorkloadScenario(
            BuildAiWorkloadScenarioFromMatrices(AiWorkloadType::AllToAll, groups, matrices));
    }
    else if (workload == "alltoallv")
    {
        AiWorkloadConfig cfg;
        cfg.workloadType = AiWorkloadType::AllToAllV;
        cfg.patternType = AiPatternType::ZipfianIncast;
        cfg.numRounds = numRounds;
        cfg.groups = groups;
        cfg.zipfianIncast.alpha = 0.8;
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
    else if (workload == "tree")
    {
        AiWorkloadScenario treeScenario;
        treeScenario.workloadType = AiWorkloadType::TreeAllReduce;
        treeScenario.groups = groups;
        treeScenario.collective.messageSizeBytes = messageSizeBytes;
        for (uint32_t round = 0; round < numRounds; ++round)
        {
            treeScenario.rounds.push_back({round, {}});
        }
        simHelper.SetAiWorkloadScenario(treeScenario);
    }
    else
    {
        NS_ABORT_MSG("Unsupported workload type: " << workload);
    }

    simHelper.Run();

    const std::string fctFile =
        outputDir.empty() ? ("rdma-fct-" + simName + ".csv")
                          : (outputDir + "/rdma/rdma-fct-" + simName + ".csv");
    const std::string jctFile =
        outputDir.empty() ? ("ai-jct-" + simName + ".csv")
                          : (outputDir + "/ai-jct-" + simName + ".csv");

    std::ifstream fctInput(fctFile);
    NS_ABORT_MSG_IF(!fctInput.is_open(), "Expected FCT trace file " << fctFile << " to exist");

    std::ifstream jctInput(jctFile);
    NS_ABORT_MSG_IF(!jctInput.is_open(), "Expected JCT trace file " << jctFile << " to exist");

    return 0;
}
