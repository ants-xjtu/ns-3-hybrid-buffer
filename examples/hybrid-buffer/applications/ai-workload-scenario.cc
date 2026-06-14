#include "ai-workload-scenario.h"

#include "ns3/abort.h"

namespace ns3
{
namespace hb
{

namespace
{

void
ValidateGroupMatrix(const std::vector<uint32_t>& group,
                    const std::vector<std::vector<uint64_t>>& matrix)
{
    const std::size_t n = group.size();
    NS_ABORT_MSG_IF(n == 0, "AI workload group must not be empty");
    NS_ABORT_MSG_IF(matrix.size() != n, "AI workload matrix row count must match group size");
    for (std::size_t row = 0; row < n; ++row)
    {
        NS_ABORT_MSG_IF(matrix[row].size() != n,
                        "AI workload matrix column count must match group size");
        NS_ABORT_MSG_IF(matrix[row][row] != 0, "AI workload matrix diagonal must be zero");
    }
}

void
ValidateGroupMetadata(const std::vector<uint32_t>& group, const AiWorkloadGroupMetadata& metadata)
{
    const std::size_t n = group.size();
    NS_ABORT_MSG_IF(metadata.logicalIds.size() != n,
                    "AI workload group logical ID count must match group size");
    NS_ABORT_MSG_IF(metadata.zipfRankOrder.size() != n,
                    "AI workload group Zipf rank order count must match group size");

    std::vector<bool> seenLogicalIds(n, false);
    std::vector<bool> seenRankOrder(n, false);
    for (std::size_t i = 0; i < n; ++i)
    {
        const uint32_t logicalId = metadata.logicalIds[i];
        NS_ABORT_MSG_IF(logicalId >= n, "AI workload logical ID out of range");
        NS_ABORT_MSG_IF(seenLogicalIds[logicalId], "AI workload logical IDs must be unique");
        seenLogicalIds[logicalId] = true;

        const uint32_t nodeIndex = metadata.zipfRankOrder[i];
        NS_ABORT_MSG_IF(nodeIndex >= n, "AI workload Zipf rank order index out of range");
        NS_ABORT_MSG_IF(seenRankOrder[nodeIndex], "AI workload Zipf rank order must be unique");
        NS_ABORT_MSG_IF(metadata.logicalIds[nodeIndex] != i,
                        "AI workload logical IDs must match Zipf rank order");
        seenRankOrder[nodeIndex] = true;
    }
}

} // namespace

void
ValidateAiWorkloadScenario(const AiWorkloadScenario& scenario)
{
    NS_ABORT_MSG_IF(scenario.groups.empty(), "AI workload groups must not be empty");
    NS_ABORT_MSG_IF(scenario.rounds.empty(), "AI workload rounds must not be empty");

    for (const auto& group : scenario.groups)
    {
        NS_ABORT_MSG_IF(group.empty(), "AI workload group must not be empty");
    }

    const bool matrixDriven = scenario.workloadType == AiWorkloadType::AllToAll ||
                              scenario.workloadType == AiWorkloadType::AllToAllV;

    if (!scenario.groupMetadata.empty())
    {
        NS_ABORT_MSG_IF(scenario.groupMetadata.size() != scenario.groups.size(),
                        "AI workload metadata group count must match group count");
        for (std::size_t g = 0; g < scenario.groups.size(); ++g)
        {
            ValidateGroupMetadata(scenario.groups[g], scenario.groupMetadata[g]);
        }
    }

    if (!matrixDriven)
    {
        NS_ABORT_MSG_IF(scenario.collective.messageSizeBytes == 0,
                        "Collective AI workloads require messageSizeBytes > 0");
    }

    for (const auto& round : scenario.rounds)
    {
        if (!matrixDriven)
        {
            continue;
        }

        NS_ABORT_MSG_IF(round.groupMatrices.size() != scenario.groups.size(),
                        "AI workload round group count must match scenario group count");
        for (std::size_t g = 0; g < scenario.groups.size(); ++g)
        {
            ValidateGroupMatrix(scenario.groups[g], round.groupMatrices[g]);
        }
    }
}

AiWorkloadScenario
BuildAiWorkloadScenarioFromMatrices(
    AiWorkloadType workloadType,
    const std::vector<std::vector<uint32_t>>& groups,
    const std::vector<std::vector<std::vector<std::vector<uint64_t>>>>& perRoundGroupMatrices)
{
    AiWorkloadScenario scenario;
    scenario.workloadType = workloadType;
    scenario.groups = groups;
    scenario.rounds.reserve(perRoundGroupMatrices.size());

    for (uint32_t roundIndex = 0; roundIndex < perRoundGroupMatrices.size(); ++roundIndex)
    {
        scenario.rounds.push_back({roundIndex, perRoundGroupMatrices[roundIndex]});
    }

    ValidateAiWorkloadScenario(scenario);
    return scenario;
}

} // namespace hb
} // namespace ns3
