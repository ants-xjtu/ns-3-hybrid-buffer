#include "ai-workload-generator.h"

#include "ns3/abort.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <random>
#include <vector>

namespace ns3
{
namespace hb
{

namespace
{

struct WeightedShare
{
    uint32_t dstIdx = 0;
    uint32_t zipfRank = 0;
    uint64_t bytes = 0;
    long double fractional = 0.0L;
};

struct GroupMatrixResult
{
    std::vector<std::vector<uint64_t>> matrix;
    std::vector<uint32_t> logicalIds;
    std::vector<uint32_t> zipfRankOrder;
};

std::vector<double>
GenerateZipfWeights(uint32_t n, double alpha)
{
    NS_ABORT_MSG_IF(!std::isfinite(alpha), "Zipfian alpha must be finite");

    std::vector<double> weights(n, 0.0);
    for (uint32_t i = 0; i < n; ++i)
    {
        weights[i] = 1.0 / std::pow(static_cast<double>(i + 1), alpha);
    }
    return weights;
}

std::vector<uint32_t>
BuildRandomizedZipfRankOrder(uint32_t groupSize, std::mt19937& rng)
{
    std::vector<uint32_t> zipfRankOrder(groupSize);
    std::iota(zipfRankOrder.begin(), zipfRankOrder.end(), 0);
    std::shuffle(zipfRankOrder.begin(), zipfRankOrder.end(), rng);
    return zipfRankOrder;
}

std::vector<uint32_t>
BuildLogicalIdsFromZipfRankOrder(const std::vector<uint32_t>& zipfRankOrder)
{
    std::vector<uint32_t> logicalIds(zipfRankOrder.size(), 0);
    for (uint32_t logicalId = 0; logicalId < zipfRankOrder.size(); ++logicalId)
    {
        logicalIds[zipfRankOrder[logicalId]] = logicalId;
    }
    return logicalIds;
}

void
PrintAllToAllVGroupMatrix(uint32_t groupIndex,
                          uint32_t numRounds,
                          const std::vector<uint32_t>& group,
                          const std::vector<uint32_t>& logicalIds,
                          const std::vector<std::vector<uint64_t>>& matrix,
                          const std::vector<uint32_t>& zipfRankOrder,
                          const ZipfianIncastParams& params)
{
    std::cout << "[AllToAllVMatrix] Group " << groupIndex << " size=" << group.size()
              << " numRounds=" << numRounds << " messageSizeBytes=" << params.baseSizeBytes
              << " alpha=" << params.alpha << " randomRankSeed=" << params.randomRankSeed;
    if (params.includeSelfInDistribution)
    {
        std::cout << " includeSelfInDistribution=true";
    }
    std::cout << std::endl;

    std::cout << "[AllToAllVMatrix] Group " << groupIndex << " physical-to-logical(randomized)";
    for (std::size_t i = 0; i < group.size(); ++i)
    {
        std::cout << " node" << group[i] << "->L" << logicalIds[i];
    }
    std::cout << std::endl;

    std::cout << "[AllToAllVMatrix] Group " << groupIndex << " shared-zipf-rank-order hot-to-cold";
    for (const auto dstIdx : zipfRankOrder)
    {
        std::cout << " " << group[dstIdx] << "(L" << logicalIds[dstIdx] << ")";
    }
    std::cout << std::endl;

    std::cout << "[AllToAllVMatrix] Group " << groupIndex
              << " rows=src nodes, cols=dst nodes, values=bytes" << std::endl;
    std::cout << "[AllToAllVMatrix] Group " << groupIndex << " header";
    for (std::size_t dstIdx = 0; dstIdx < group.size(); ++dstIdx)
    {
        std::cout << " " << group[dstIdx] << "(L" << logicalIds[dstIdx] << ")";
    }
    std::cout << " rowTotal" << std::endl;

    std::vector<uint64_t> colTotals(group.size(), 0);
    for (std::size_t srcIdx = 0; srcIdx < group.size(); ++srcIdx)
    {
        uint64_t rowTotal = 0;
        std::cout << "[AllToAllVMatrix] Group " << groupIndex << " row " << group[srcIdx] << "(L"
                  << logicalIds[srcIdx] << ")";
        for (std::size_t dstIdx = 0; dstIdx < group.size(); ++dstIdx)
        {
            const uint64_t bytes = matrix[srcIdx][dstIdx];
            rowTotal += bytes;
            colTotals[dstIdx] += bytes;
            std::cout << " " << bytes;
        }
        std::cout << " " << rowTotal << std::endl;
    }

    std::cout << "[AllToAllVMatrix] Group " << groupIndex << " colTotal";
    for (const auto bytes : colTotals)
    {
        std::cout << " " << bytes;
    }
    std::cout << std::endl;
}

GroupMatrixResult
BuildZipfianGroupMatrix(uint32_t groupSize, const ZipfianIncastParams& params, std::mt19937& rng)
{
    NS_ABORT_MSG_IF(groupSize < 2, "Zipfian AllToAllV requires group size >= 2");
    NS_ABORT_MSG_IF(params.baseSizeBytes == 0, "Zipfian AllToAllV baseSizeBytes must be > 0");

    const uint32_t numWeightedDestinations =
        params.includeSelfInDistribution ? groupSize : groupSize - 1;
    const auto weights = GenerateZipfWeights(numWeightedDestinations, params.alpha);
    const long double weightSum = std::accumulate(weights.begin(), weights.end(), 0.0L);
    NS_ABORT_MSG_IF(weightSum <= 0.0L, "Zipfian AllToAllV destination weight sum is zero");

    GroupMatrixResult result;
    result.matrix.assign(groupSize, std::vector<uint64_t>(groupSize, 0));
    result.zipfRankOrder = BuildRandomizedZipfRankOrder(groupSize, rng);
    result.logicalIds = BuildLogicalIdsFromZipfRankOrder(result.zipfRankOrder);

    for (uint32_t src = 0; src < groupSize; ++src)
    {
        std::vector<WeightedShare> shares;
        shares.reserve(numWeightedDestinations);
        uint64_t assigned = 0;
        uint32_t zipfRank = 0;
        for (const uint32_t dst : result.zipfRankOrder)
        {
            if (!params.includeSelfInDistribution && src == dst)
            {
                continue;
            }

            const long double ideal = static_cast<long double>(params.baseSizeBytes) *
                                      static_cast<long double>(weights[zipfRank]) / weightSum;
            const long double floored = std::floor(ideal);
            WeightedShare share;
            share.dstIdx = dst;
            share.zipfRank = zipfRank;
            share.bytes = static_cast<uint64_t>(floored);
            share.fractional = ideal - floored;
            shares.push_back(share);
            assigned += share.bytes;
            zipfRank++;
        }

        NS_ABORT_MSG_IF(assigned > params.baseSizeBytes,
                        "Zipfian AllToAllV assigned more bytes than the sender total");
        uint64_t remaining = params.baseSizeBytes - assigned;
        std::sort(shares.begin(),
                  shares.end(),
                  [](const WeightedShare& lhs, const WeightedShare& rhs) {
                      if (lhs.fractional != rhs.fractional)
                      {
                          return lhs.fractional > rhs.fractional;
                      }
                      if (lhs.zipfRank != rhs.zipfRank)
                      {
                          return lhs.zipfRank < rhs.zipfRank;
                      }
                      return lhs.dstIdx < rhs.dstIdx;
                  });

        for (uint64_t i = 0; i < remaining; ++i)
        {
            shares[i % shares.size()].bytes++;
        }

        for (const auto& share : shares)
        {
            if (!params.includeSelfInDistribution || share.dstIdx != src)
            {
                result.matrix[src][share.dstIdx] = share.bytes;
            }
        }
    }

    return result;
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

    std::mt19937 rng(config.zipfianIncast.randomRankSeed);
    std::vector<std::vector<std::vector<uint64_t>>> groupMatrices;
    std::vector<AiWorkloadGroupMetadata> groupMetadata;
    groupMatrices.reserve(config.groups.size());
    groupMetadata.reserve(config.groups.size());
    for (uint32_t groupIndex = 0; groupIndex < config.groups.size(); ++groupIndex)
    {
        const auto& group = config.groups[groupIndex];
        auto result = BuildZipfianGroupMatrix(group.size(), config.zipfianIncast, rng);
        PrintAllToAllVGroupMatrix(groupIndex,
                                  config.numRounds,
                                  group,
                                  result.logicalIds,
                                  result.matrix,
                                  result.zipfRankOrder,
                                  config.zipfianIncast);
        groupMetadata.push_back({result.logicalIds, result.zipfRankOrder});
        groupMatrices.push_back(std::move(result.matrix));
    }

    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> perRoundGroupMatrices;
    perRoundGroupMatrices.reserve(config.numRounds);
    for (uint32_t round = 0; round < config.numRounds; ++round)
    {
        perRoundGroupMatrices.push_back(groupMatrices);
    }

    auto scenario = BuildAiWorkloadScenarioFromMatrices(config.workloadType,
                                                        config.groups,
                                                        perRoundGroupMatrices);
    scenario.includeSelfInDistribution = config.zipfianIncast.includeSelfInDistribution;
    scenario.groupMetadata = std::move(groupMetadata);
    ValidateAiWorkloadScenario(scenario);
    return scenario;
}

} // namespace hb
} // namespace ns3
