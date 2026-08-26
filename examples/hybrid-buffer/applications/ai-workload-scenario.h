#ifndef HYBRID_BUFFER_AI_WORKLOAD_SCENARIO_H
#define HYBRID_BUFFER_AI_WORKLOAD_SCENARIO_H

#include <cstdint>
#include <vector>

namespace ns3
{
namespace hb
{

enum class AiWorkloadType
{
    AllToAllV,
    AllToAll,
    RingAllReduce,
    TreeAllReduce,
    TreeAllReduceChunked
};

enum class AiPatternType
{
    None,
    ZipfianIncast
};

struct AiWorkloadRound
{
    uint32_t roundIndex = 0;
    std::vector<std::vector<std::vector<uint64_t>>> groupMatrices;
};

struct AiWorkloadGroupMetadata
{
    std::vector<uint32_t> logicalIds;
    std::vector<uint32_t> zipfRankOrder;
};

struct AiCollectiveParams
{
    uint64_t messageSizeBytes = 0;
    uint32_t numChunks = 1;
};

struct ZipfianIncastParams
{
    double alpha = 0.8;
    uint64_t baseSizeBytes = 0;
    uint32_t randomRankSeed = 1;
    // Allocate the logical message across all group members before dropping the self share.
    bool includeSelfInDistribution = false;
};

struct AiWorkloadConfig
{
    AiWorkloadType workloadType = AiWorkloadType::AllToAllV;
    AiPatternType patternType = AiPatternType::None;
    uint32_t numRounds = 0;
    std::vector<std::vector<uint32_t>> groups;
    ZipfianIncastParams zipfianIncast;
};

struct AiWorkloadScenario
{
    AiWorkloadType workloadType = AiWorkloadType::AllToAllV;
    bool includeSelfInDistribution = false;
    std::vector<std::vector<uint32_t>> groups;
    std::vector<AiWorkloadGroupMetadata> groupMetadata;
    AiCollectiveParams collective;
    std::vector<AiWorkloadRound> rounds;
};

void ValidateAiWorkloadScenario(const AiWorkloadScenario& scenario);

AiWorkloadScenario BuildAiWorkloadScenarioFromMatrices(
    AiWorkloadType workloadType,
    const std::vector<std::vector<uint32_t>>& groups,
    const std::vector<std::vector<std::vector<std::vector<uint64_t>>>>& perRoundGroupMatrices);

} // namespace hb
} // namespace ns3

#endif
