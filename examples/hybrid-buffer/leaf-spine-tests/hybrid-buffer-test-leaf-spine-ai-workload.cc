#include "../applications/ai-workload-generator.h"
#include "../applications/ai-workload-helper.h"
#include "../applications/ai-workload-scenario.h"
#include "../applications/ai-workload-tracker.h"
#include "../helper/leaf-spine-sim-helper.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

#include <fstream>

using namespace ns3;
using namespace ns3::hb;

static std::vector<std::vector<uint32_t>>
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

static std::vector<std::vector<std::vector<std::vector<uint64_t>>>>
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

static void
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

    AiWorkloadTopologyContext context;
    helper.SetScenario(treeScenario);
    helper.Install(context);

    TreeNodeState& treeState = WorkloadTracker::GetInstance().GetTreeNodeState(1);
    NS_ABORT_MSG_IF(treeState.node_id != 1,
                    "Expected TreeAllReduce helper install to build tree node state for node 1");
}

int
main(int argc, char* argv[])
{
    bool selfTest = true;
    std::string simName = "leaf-spine-ai-workload-smoke";
    std::string workload = "alltoallv";
    uint32_t numRounds = 1;
    uint32_t numHosts = 4;
    uint64_t messageSizeBytes = 1024;
    uint32_t stopTimeMs = 200;
    uint32_t rdmaWindowBytes = 0;
    std::string rdmaInitialRate = "";
    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run AI workload helper self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("Workload", "AI workload type: alltoall, alltoallv, ring, or tree.", workload);
    cmd.AddValue("NumRounds", "Number of AI workload rounds to run in the smoke test.", numRounds);
    cmd.AddValue("NumHosts", "Number of hosts in the single AI workload group.", numHosts);
    cmd.AddValue("MessageSizeBytes", "Message size in bytes for the selected workload.", messageSizeBytes);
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
        RunScenarioValidationSelfTest();
        return 0;
    }

    NS_ABORT_MSG_IF(numHosts == 0 || (numHosts % 2) != 0,
                    "NumHosts must be a positive even number");

    const auto groups = BuildSingleGroup(numHosts);
    const uint32_t serversPerLeaf = numHosts / 2;

    LeafSpineSimHelper simHelper(simName, MilliSeconds(0), MilliSeconds(stopTimeMs));
    simHelper.ConfigTopology(1,
                             2,
                             serversPerLeaf,
                             DataRate("100Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(1),
                             MicroSeconds(1));
    simHelper.SetRdmaWindow(rdmaWindowBytes);
    if (!rdmaInitialRate.empty())
    {
        simHelper.SetRdmaInitialRate(DataRate(rdmaInitialRate));
    }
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
        cfg.zipfianIncast.baseSizeBytes = messageSizeBytes;
        simHelper.SetAiWorkloadConfig(cfg);
    }
    else if (workload == "ring")
    {
        AiWorkloadScenario ringScenario;
        ringScenario.workloadType = AiWorkloadType::RingAllReduce;
        ringScenario.groups = groups;
        ringScenario.collective.messageSizeBytes = messageSizeBytes;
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

    const std::string traceFile = "rdma-fct-" + simName + ".csv";
    const std::string jctFile = "ai-jct-" + simName + ".csv";
    std::ifstream input(traceFile);
    NS_ABORT_MSG_IF(!input.is_open(), "Expected FCT trace file " << traceFile << " to exist");

    std::string line;
    uint32_t lineCount = 0;
    while (std::getline(input, line))
    {
        ++lineCount;
    }
    NS_ABORT_MSG_IF(lineCount < 2, "Expected FCT trace file to contain header plus data");

    std::ifstream jctInput(jctFile);
    NS_ABORT_MSG_IF(!jctInput.is_open(), "Expected JCT trace file " << jctFile << " to exist");

    uint32_t jctLineCount = 0;
    while (std::getline(jctInput, line))
    {
        ++jctLineCount;
    }
    NS_ABORT_MSG_IF(jctLineCount < (numRounds + 1),
                    "Expected JCT trace file to contain one header plus one line per round");

    return 0;
}
