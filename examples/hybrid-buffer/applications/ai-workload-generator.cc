#include "ai-workload-generator.h"

#include "ns3/abort.h"

#include <algorithm>
#include <cmath>

namespace ns3
{
namespace hb
{

namespace
{

std::vector<double>
GenerateZipfWeights(uint32_t n, double alpha)
{
    std::vector<double> weights(n, 0.0);
    double sum = 0.0;
    for (uint32_t i = 0; i < n; ++i)
    {
        weights[i] = 1.0 / std::pow(static_cast<double>(i + 1), alpha);
        sum += weights[i];
    }
    for (double& weight : weights)
    {
        weight /= sum;
    }
    return weights;
}

std::vector<std::vector<uint64_t>>
BuildZipfianIncastMatrix(uint32_t groupSize, const ZipfianIncastParams& params)
{
    NS_ABORT_MSG_IF(groupSize < 2, "Zipfian incast requires group size >= 2");
    NS_ABORT_MSG_IF(params.baseSizeBytes == 0, "Zipfian incast baseSizeBytes must be > 0");

    const auto weights = GenerateZipfWeights(groupSize, params.alpha);
    const double maxWeight = *std::max_element(weights.begin(), weights.end());

    std::vector<uint64_t> receiverTotals(groupSize, 0);
    for (uint32_t dst = 0; dst < groupSize; ++dst)
    {
        receiverTotals[dst] =
            static_cast<uint64_t>(std::llround(static_cast<double>(params.baseSizeBytes) *
                                               (weights[dst] / maxWeight)));
    }

    std::vector<std::vector<uint64_t>> matrix(groupSize, std::vector<uint64_t>(groupSize, 0));
    for (uint32_t dst = 0; dst < groupSize; ++dst)
    {
        const uint64_t perSender = receiverTotals[dst] / (groupSize - 1);
        for (uint32_t src = 0; src < groupSize; ++src)
        {
            if (src != dst)
            {
                matrix[src][dst] = perSender;
            }
        }

        uint64_t current = 0;
        for (uint32_t src = 0; src < groupSize; ++src)
        {
            current += matrix[src][dst];
        }
        const uint64_t diff = receiverTotals[dst] - current;
        if (diff != 0)
        {
            for (uint32_t src = 0; src < groupSize; ++src)
            {
                if (src != dst)
                {
                    matrix[src][dst] += diff;
                    break;
                }
            }
        }
    }

    return matrix;
}

} // namespace

AiWorkloadScenario
GenerateAiWorkloadScenario(const AiWorkloadConfig& config)
{
    NS_ABORT_MSG_IF(config.numRounds == 0, "AI workload config numRounds must be > 0");
    NS_ABORT_MSG_IF(config.groups.empty(), "AI workload config groups must not be empty");
    NS_ABORT_MSG_IF(config.workloadType != AiWorkloadType::AllToAllV,
                    "Only AllToAllV config generation is supported in the first version");
    NS_ABORT_MSG_IF(config.patternType != AiPatternType::ZipfianIncast,
                    "Only ZipfianIncast config generation is supported in the first version");

    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> perRoundGroupMatrices;
    perRoundGroupMatrices.reserve(config.numRounds);

    for (uint32_t round = 0; round < config.numRounds; ++round)
    {
        std::vector<std::vector<std::vector<uint64_t>>> groupMatrices;
        groupMatrices.reserve(config.groups.size());
        for (const auto& group : config.groups)
        {
            groupMatrices.push_back(BuildZipfianIncastMatrix(group.size(), config.zipfianIncast));
        }
        perRoundGroupMatrices.push_back(groupMatrices);
    }

    return BuildAiWorkloadScenarioFromMatrices(config.workloadType,
                                               config.groups,
                                               perRoundGroupMatrices);
}

} // namespace hb
} // namespace ns3
