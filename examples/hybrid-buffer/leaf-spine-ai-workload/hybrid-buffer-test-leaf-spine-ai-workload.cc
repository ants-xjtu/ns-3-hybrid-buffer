#include "../applications/ai-workload-generator.h"
#include "../applications/ai-workload-scenario.h"
#include "../helper/leaf-spine-sim-helper.h"
#include "../helper/topology-config.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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
constexpr uint64_t kDefaultMessageSizeBytes = 150ull * 1024ull * 1024ull;
constexpr uint32_t kPureSramBufferNum = 1u << 20;
const char* kDefaultTopologyYaml =
    "examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology400GLeafSpine8x16x8.yaml";

bool
HasCommandLineValue(int argc, char* argv[], const std::string& name)
{
    const std::string flag = "--" + name;
    const std::string flagWithEquals = flag + "=";
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg(argv[i]);
        if (arg == flag || arg.rfind(flagWithEquals, 0) == 0)
        {
            return true;
        }
    }
    return false;
}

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
ResolveRdmaWindowBdps(uint32_t requestedWindowBdps, LeafSpineSimHelper& simHelper)
{
    NS_ABORT_MSG_IF(requestedWindowBdps == 0, "RdmaWindowBdps must be greater than 0");

    const uint64_t bdp = simHelper.GetBdp();
    constexpr uint64_t maxWindow = std::numeric_limits<uint32_t>::max();
    NS_ABORT_MSG_IF(bdp > maxWindow / requestedWindowBdps,
                    "RDMA window exceeds uint32_t range: " << bdp << " * " << requestedWindowBdps);

    const uint64_t resolved = bdp * requestedWindowBdps;
    NS_ABORT_MSG_IF(resolved > std::numeric_limits<uint32_t>::max(),
                    "RDMA window exceeds uint32_t range: " << resolved);
    return resolved;
}

std::vector<std::vector<std::vector<std::vector<uint64_t>>>>
BuildAllToAllMatrices(const std::vector<std::vector<uint32_t>>& groups,
                      uint32_t numRounds,
                      uint64_t messageSizeBytes)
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
            const uint64_t perDestination = messageSizeBytes / groupSize;
            const uint64_t remainder = messageSizeBytes % groupSize;

            for (uint32_t src = 0; src < groupSize; ++src)
            {
                for (uint32_t dst = 0; dst < groupSize; ++dst)
                {
                    if (src == dst)
                    {
                        continue;
                    }
                    matrix[src][dst] = perDestination + (dst < remainder ? 1 : 0);
                }
            }

            groupMatrices.push_back(matrix);
        }

        perRoundGroupMatrices.push_back(groupMatrices);
    }

    return perRoundGroupMatrices;
}

uint64_t
ResolveRingMessageSizeBytes(uint32_t groupSize, uint64_t messageSizeBytes)
{
    NS_ABORT_MSG_IF(groupSize < 2, "Ring requires group size >= 2");
    const uint64_t perNodeReceiveEvents = 2ull * (groupSize - 1);
    return std::max<uint64_t>(1, messageSizeBytes / perNodeReceiveEvents);
}

TrafficManagerConfig
ConfigureSingleBufferModel(TrafficManagerConfig config,
                           const std::string& bm,
                           bool keepFixedConfig = false)
{
    if (strcasecmp(bm.c_str(), "dt-sram") == 0)
    {
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            config.sramBufferNum = kPureSramBufferNum;
        }
    }
    else if (config.ConfigureDtVariant(bm))
    {
        if (!keepFixedConfig)
        {
            config.sramBufferNum = 64 << 10;
        }
    }
    else if (config.ConfigureBbmVariant(bm))
    {
        if (!keepFixedConfig)
        {
            config.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            config.sramBufferNum = 64 << 10;
        }
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        if (!keepFixedConfig)
        {
            config.sramBufferNum = 64 << 10;
        }
    }
    else if (config.ConfigureThemisVariant(bm))
    {
        if (!keepFixedConfig)
        {
            config.sramBufferNum = 64 << 10;
        }
    }
    else
    {
        NS_ABORT_MSG("Unsupported bm: " << bm);
    }

    return config;
}

void
ConfigureBufferModel(LeafSpineSimHelper& simHelper,
                     const std::string& leafBm,
                     const std::string& spineBm,
                     bool keepFixedConfig = false)
{
    TrafficManagerConfig leafConfig =
        ConfigureSingleBufferModel(simHelper.GetLeafConfig(), leafBm, keepFixedConfig);
    TrafficManagerConfig spineConfig =
        ConfigureSingleBufferModel(simHelper.GetSpineConfig(), spineBm, keepFixedConfig);

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
}

void
ValidateThemisPortwiseOverrides(LeafSpineSimHelper& simHelper,
                                bool overrideSwapOutAlpha,
                                bool overrideSwapInAlpha,
                                double swapOutAlpha,
                                double swapInAlpha)
{
    if (!overrideSwapOutAlpha && !overrideSwapInAlpha)
    {
        return;
    }

    if (overrideSwapOutAlpha)
    {
        NS_ABORT_MSG_IF(!std::isfinite(swapOutAlpha), "ThemisPortwiseSwapOutAlpha must be finite");
        NS_ABORT_MSG_IF(swapOutAlpha <= 0.0,
                        "ThemisPortwiseSwapOutAlpha must be greater than zero");
    }
    if (overrideSwapInAlpha)
    {
        NS_ABORT_MSG_IF(!std::isfinite(swapInAlpha), "ThemisPortwiseSwapInAlpha must be finite");
        NS_ABORT_MSG_IF(swapInAlpha <= 0.0, "ThemisPortwiseSwapInAlpha must be greater than zero");
    }

    const auto& leafConfig = simHelper.GetLeafConfig();
    const auto& spineConfig = simHelper.GetSpineConfig();
    const bool leafIsPortwise =
        leafConfig.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        leafConfig.themisVariant == TrafficManagerConfig::ThemisVariant::PORTWISE;
    const bool spineIsPortwise =
        spineConfig.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS &&
        spineConfig.themisVariant == TrafficManagerConfig::ThemisVariant::PORTWISE;
    NS_ABORT_MSG_IF(!leafIsPortwise && !spineIsPortwise,
                    "ThemisPortwiseSwapOutAlpha and ThemisPortwiseSwapInAlpha overrides require "
                    "LeafBm or SpineBm to use themis-sbm-o<out>-i<in>");

    auto validateConfig = [&](const TrafficManagerConfig& config, const char* switchRole) {
        if (config.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS ||
            config.themisVariant != TrafficManagerConfig::ThemisVariant::PORTWISE)
        {
            return;
        }
        if (overrideSwapOutAlpha)
        {
            NS_ABORT_MSG_IF(config.themisPortwiseSwapOutAlpha != swapOutAlpha,
                            "ThemisPortwiseSwapOutAlpha "
                                << swapOutAlpha << " does not match " << switchRole
                                << " BM's encoded swap-out alpha "
                                << config.themisPortwiseSwapOutAlpha << "; change the BM name");
        }
        if (overrideSwapInAlpha)
        {
            NS_ABORT_MSG_IF(config.themisPortwiseSwapInAlpha != swapInAlpha,
                            "ThemisPortwiseSwapInAlpha "
                                << swapInAlpha << " does not match " << switchRole
                                << " BM's encoded swap-in alpha "
                                << config.themisPortwiseSwapInAlpha << "; change the BM name");
        }
    };

    validateConfig(leafConfig, "leaf");
    validateConfig(spineConfig, "spine");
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

    NS_ABORT_MSG_IF(ResolveRdmaWindowBdps(1, simHelper) != simHelper.GetBdp(),
                    "Expected 1x RDMA window to equal 1 BDP");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBdps(2, simHelper) != 2 * simHelper.GetBdp(),
                    "Expected 2x RDMA window to equal 2 BDPs");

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
    NS_ABORT_MSG_IF(leafBalanced16Groups.size() != 16 || leafBalanced16Groups[0].size() != 16,
                    "Expected leaf-balanced16 to build 16 groups of 16 hosts");
    NS_ABORT_MSG_IF(leafBalanced16Groups[0][0] != 0 || leafBalanced16Groups[0][1] != 16,
                    "Expected leaf-balanced16 to cover every leaf in slot order");

    const auto leafBalanced32Groups = BuildGroups("leaf-balanced32", 16, 16);
    NS_ABORT_MSG_IF(leafBalanced32Groups.size() != 8 || leafBalanced32Groups[0].size() != 32,
                    "Expected leaf-balanced32 to build 8 groups of 32 hosts");
    NS_ABORT_MSG_IF(leafBalanced32Groups[0][0] != 0 || leafBalanced32Groups[0][1] != 1 ||
                        leafBalanced32Groups[0][2] != 16 || leafBalanced32Groups[0][3] != 17,
                    "Expected leaf-balanced32 to take two servers from every leaf");

    const auto leafBalanced16In4x8x16Groups = BuildGroups("leaf-balanced16", 8, 16);
    NS_ABORT_MSG_IF(leafBalanced16In4x8x16Groups.size() != 8 ||
                        leafBalanced16In4x8x16Groups[0].size() != 16,
                    "Expected 4x8x16 leaf-balanced16 to build 8 groups of 16 hosts");

    constexpr uint64_t allToAllTestMessageSize = 1003;
    const auto allToAllMatrices = BuildAllToAllMatrices({{0, 1, 2, 3}}, 1, allToAllTestMessageSize);
    const auto& allToAllMatrix = allToAllMatrices[0][0];
    for (uint32_t src = 0; src < allToAllMatrix.size(); ++src)
    {
        uint64_t txTotal = 0;
        for (uint32_t dst = 0; dst < allToAllMatrix[src].size(); ++dst)
        {
            const uint64_t fullShare =
                allToAllTestMessageSize / allToAllMatrix.size() +
                (dst < allToAllTestMessageSize % allToAllMatrix.size() ? 1 : 0);
            NS_ABORT_MSG_IF(src == dst && allToAllMatrix[src][dst] != 0,
                            "Expected AllToAll matrix diagonal to stay zero");
            NS_ABORT_MSG_IF(src != dst && allToAllMatrix[src][dst] != fullShare,
                            "Expected AllToAll flow to preserve its N-way destination share");
            txTotal += allToAllMatrix[src][dst];
        }
        const uint64_t selfShare = allToAllTestMessageSize / allToAllMatrix.size() +
                                   (src < allToAllTestMessageSize % allToAllMatrix.size() ? 1 : 0);
        NS_ABORT_MSG_IF(txTotal + selfShare != allToAllTestMessageSize,
                        "Expected AllToAll transmission to remove only the self share");
    }

    AiWorkloadConfig allToAllVCfg;
    allToAllVCfg.workloadType = AiWorkloadType::AllToAllV;
    allToAllVCfg.patternType = AiPatternType::ZipfianIncast;
    allToAllVCfg.numRounds = 1;
    allToAllVCfg.groups = {{0, 1, 2, 3}, {4, 5, 6, 7}};
    allToAllVCfg.zipfianIncast.alpha = 0.8;
    allToAllVCfg.zipfianIncast.baseSizeBytes = 1000;
    allToAllVCfg.zipfianIncast.randomRankSeed = 7;
    allToAllVCfg.zipfianIncast.includeSelfInDistribution = true;
    const auto allToAllVScenario = GenerateAiWorkloadScenario(allToAllVCfg);
    const auto& allToAllVGroupMatrices = allToAllVScenario.rounds[0].groupMatrices;
    NS_ABORT_MSG_IF(!allToAllVScenario.includeSelfInDistribution,
                    "Expected AllToAllV scenario to preserve the self-share mode");
    NS_ABORT_MSG_IF(allToAllVGroupMatrices.size() != 2,
                    "Expected AllToAllV self-test to generate two group matrices");
    NS_ABORT_MSG_IF(allToAllVScenario.groupMetadata.size() != 2,
                    "Expected AllToAllV self-test to generate group metadata");
    NS_ABORT_MSG_IF(allToAllVScenario.groupMetadata[0].zipfRankOrder ==
                        allToAllVScenario.groupMetadata[1].zipfRankOrder,
                    "Expected AllToAllV groups to use different randomized destination rankings");
    for (uint32_t groupId = 0; groupId < allToAllVGroupMatrices.size(); ++groupId)
    {
        const auto& matrix = allToAllVGroupMatrices[groupId];
        const auto& metadata = allToAllVScenario.groupMetadata[groupId];
        uint64_t matrixTotal = 0;
        NS_ABORT_MSG_IF(metadata.logicalIds.size() != matrix.size(),
                        "Expected AllToAllV logical ID metadata to match matrix size");
        NS_ABORT_MSG_IF(metadata.zipfRankOrder.size() != matrix.size(),
                        "Expected AllToAllV Zipf rank metadata to match matrix size");
        for (uint32_t rank = 0; rank < metadata.zipfRankOrder.size(); ++rank)
        {
            NS_ABORT_MSG_IF(metadata.logicalIds[metadata.zipfRankOrder[rank]] != rank,
                            "Expected AllToAllV logical IDs to follow shared Zipf rank order");
        }

        for (uint32_t src = 0; src < matrix.size(); ++src)
        {
            uint64_t txTotal = 0;
            uint64_t previousRankBytes = 0;
            bool havePreviousRank = false;
            for (const uint32_t dst : metadata.zipfRankOrder)
            {
                if (src == dst)
                {
                    NS_ABORT_MSG_IF(matrix[src][dst] != 0,
                                    "Expected AllToAllV self-test matrix diagonal to stay zero");
                    continue;
                }
                if (havePreviousRank)
                {
                    NS_ABORT_MSG_IF(previousRankBytes < matrix[src][dst],
                                    "Expected AllToAllV rows to follow shared Zipf rank order");
                }
                previousRankBytes = matrix[src][dst];
                havePreviousRank = true;
            }
            for (uint32_t dst = 0; dst < matrix[src].size(); ++dst)
            {
                NS_ABORT_MSG_IF(src == dst && matrix[src][dst] != 0,
                                "Expected AllToAllV self-test matrix diagonal to stay zero");
                txTotal += matrix[src][dst];
            }
            const uint32_t otherSrc = (src + 1) % matrix.size();
            const uint64_t selfShare = matrix[otherSrc][src];
            NS_ABORT_MSG_IF(txTotal + selfShare != allToAllVCfg.zipfianIncast.baseSizeBytes,
                            "Expected AllToAllV transmission to remove only the self share");
            matrixTotal += txTotal;
        }
        NS_ABORT_MSG_IF(
            matrixTotal != (matrix.size() - 1) * allToAllVCfg.zipfianIncast.baseSizeBytes,
            "Expected AllToAllV matrix to remove one full logical message of self shares");
    }

    NS_ABORT_MSG_IF(ResolveRingMessageSizeBytes(16, kDefaultMessageSizeBytes) * 30 !=
                        kDefaultMessageSizeBytes,
                    "Expected 16-node ring message sizing to preserve the receive target");
    NS_ABORT_MSG_IF(ResolveRingMessageSizeBytes(8, kDefaultMessageSizeBytes) == 0,
                    "Expected 8-node ring message sizing to be non-zero");

    ConfigureBufferModel(simHelper, "dt-sram", "dt-sram");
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

    ConfigureBufferModel(simHelper, "dt-sram", "dt-spill");
    const TrafficManagerConfig& mixedLeafConfig = simHelper.GetLeafConfig();
    NS_ABORT_MSG_IF(mixedLeafConfig.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY,
                    "Expected mixed config to keep SRAM_ONLY at leafs");
    NS_ABORT_MSG_IF(mixedLeafConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected mixed config to use DT at leafs");
    NS_ABORT_MSG_IF(mixedLeafConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                    "Expected mixed config to use SRAM_ONLY admission at leafs");

    const TrafficManagerConfig& mixedSpineConfig = simHelper.GetSpineConfig();
    NS_ABORT_MSG_IF(mixedSpineConfig.bufferModel != TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                    "Expected mixed config to use DRAM_DIRECT at spines");
    NS_ABORT_MSG_IF(mixedSpineConfig.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::DT,
                    "Expected mixed config to use DT at spines");
    NS_ABORT_MSG_IF(mixedSpineConfig.admissionPolicy !=
                        TrafficManagerConfig::AdmissionPolicy::HYBRID,
                    "Expected mixed config to use HYBRID admission at spines");

    ConfigureBufferModel(simHelper, "themis-sbm-o8-i0p5", "themis-sbm-o4-i0p125");
    ValidateThemisPortwiseOverrides(simHelper, false, false, 0.0, 0.0);
    NS_ABORT_MSG_IF(simHelper.GetLeafConfig().themisVariant !=
                            TrafficManagerConfig::ThemisVariant::PORTWISE ||
                        simHelper.GetLeafConfig().themisPortwiseSwapOutAlpha != 8.0 ||
                        simHelper.GetLeafConfig().themisPortwiseSwapInAlpha != 0.5,
                    "Expected encoded Themis portwise alpha values at leaf switches");
    NS_ABORT_MSG_IF(simHelper.GetSpineConfig().themisVariant !=
                            TrafficManagerConfig::ThemisVariant::PORTWISE ||
                        simHelper.GetSpineConfig().themisPortwiseSwapOutAlpha != 4.0 ||
                        simHelper.GetSpineConfig().themisPortwiseSwapInAlpha != 0.125,
                    "Expected encoded Themis portwise alpha values at spine switches");

    ConfigureBufferModel(simHelper, "themis-sbm-o8-i0p5", "themis-sbm-o8-i0p5");
    ValidateThemisPortwiseOverrides(simHelper, true, true, 8.0, 0.5);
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
    std::string leafBm = "";
    std::string spineBm = "";
    std::string outputDir = "";
    std::string jctOutputFile = "";
    std::string topologyYaml = kDefaultTopologyYaml;
    uint32_t numRounds = 1;
    uint64_t messageSizeBytes = kDefaultMessageSizeBytes;
    uint32_t stopTimeMs = 1000;
    uint32_t measureWindowUs = 1;
    bool enableTracing = false;
    bool enableDropTracing = false;
    uint32_t progressIntervalUs = 0;
    uint32_t rdmaWindowBdps = 1;
    uint32_t rdmaRtoUs = 40000;
    uint32_t rdmaDataTrafficClass = 7;
    double allToAllVSkew = 0.8;
    uint32_t allToAllVRandomRankSeed = 1;
    std::string rdmaInitialRate = "";
    const TrafficManagerConfig defaultTrafficManagerConfig;
    double themisPortwiseSwapOutAlpha = defaultTrafficManagerConfig.themisPortwiseSwapOutAlpha;
    double themisPortwiseSwapInAlpha = defaultTrafficManagerConfig.themisPortwiseSwapInAlpha;

    const bool overrideThemisPortwiseSwapOutAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapOutAlpha");
    const bool overrideThemisPortwiseSwapInAlpha =
        HasCommandLineValue(argc, argv, "ThemisPortwiseSwapInAlpha");

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("Workload", "AI workload type: alltoall, alltoallv, or ring.", workload);
    cmd.AddValue("GroupMode",
                 "Host grouping mode: stride, stride16, contiguous<N>, or leaf-balanced<N>.",
                 groupMode);
    cmd.AddValue("bm",
                 "Default buffer management scheme for both leaf and spine; Themis portwise "
                 "variants use themis-sbm-o<out>-i<in>.",
                 bm);
    cmd.AddValue("LeafBm",
                 "Optional leaf BM; Themis portwise variants use themis-sbm-o<out>-i<in>.",
                 leafBm);
    cmd.AddValue("SpineBm",
                 "Optional spine BM; Themis portwise variants use themis-sbm-o<out>-i<in>.",
                 spineBm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("JctOutputFile", "Explicit output path for the AI JCT CSV.", jctOutputFile);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);
    cmd.AddValue("NumRounds", "Number of AI workload rounds.", numRounds);
    cmd.AddValue("MessageSizeBytes",
                 "Per-node logical message size before removing the self share.",
                 messageSizeBytes);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("EnableTracing",
                 "Enable per-MMU statistics tracing; final switch summary and FCT/JCT stay enabled.",
                 enableTracing);
    cmd.AddValue("EnableDropTracing",
                 "Enable detailed device/queue-disc drop CSVs and per-drop console logs.",
                 enableDropTracing);
    cmd.AddValue("ProgressIntervalUs",
                 "Print simulation progress every N microseconds. Set to 0 to disable.",
                 progressIntervalUs);
    cmd.AddValue("RdmaWindowBdps",
                 "RDMA window as a positive integer multiple of BDP.",
                 rdmaWindowBdps);
    cmd.AddValue("RdmaRtoUs", "RDMA retransmission timeout in microseconds.", rdmaRtoUs);
    cmd.AddValue("RdmaDataTrafficClass",
                 "Traffic class used by switches for RDMA data packets. ACK/NACK stay at TC0.",
                 rdmaDataTrafficClass);
    cmd.AddValue("AllToAllVSkew", "Zipfian skew parameter for AllToAllV.", allToAllVSkew);
    cmd.AddValue("AllToAllVRandomRankSeed",
                 "Seed for per-group AllToAllV randomized Zipf destination ranking.",
                 allToAllVRandomRankSeed);
    cmd.AddValue("AllToAllVLogicalIdSeed",
                 "Deprecated alias for AllToAllVRandomRankSeed.",
                 allToAllVRandomRankSeed);
    cmd.AddValue("RdmaInitialRate",
                 "Optional initial RDMA per-QP rate, for example 50Gbps. Empty keeps line rate.",
                 rdmaInitialRate);
    cmd.AddValue("ThemisPortwiseSwapOutAlpha",
                 "Themis portwise swap-out alpha; must match the value encoded in "
                 "LeafBm or SpineBm (themis-sbm-o<out>-i<in>).",
                 themisPortwiseSwapOutAlpha);
    cmd.AddValue("ThemisPortwiseSwapInAlpha",
                 "Themis portwise swap-in alpha; must match the value encoded in "
                 "LeafBm or SpineBm (themis-sbm-o<out>-i<in>).",
                 themisPortwiseSwapInAlpha);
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

    NS_ABORT_MSG_IF(rdmaDataTrafficClass >= simHelper.GetNPriorityLeaf(),
                    "RdmaDataTrafficClass " << rdmaDataTrafficClass
                                            << " must be smaller than leaf nTrafficClass "
                                            << simHelper.GetNPriorityLeaf());
    NS_ABORT_MSG_IF(rdmaDataTrafficClass >= simHelper.GetNPrioritySpine(),
                    "RdmaDataTrafficClass " << rdmaDataTrafficClass
                                            << " must be smaller than spine nTrafficClass "
                                            << simHelper.GetNPrioritySpine());

    const auto groups = BuildGroups(groupMode, numLeafs, serversPerLeaf);

    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetEnableFlowMonitor(false);
    simHelper.SetEnableSwitchSummary(true);
    simHelper.SetEnableDropTracing(enableDropTracing);
    if (progressIntervalUs > 0)
    {
        simHelper.SetProgressInterval(MicroSeconds(progressIntervalUs));
    }
    const std::string resolvedLeafBm = leafBm.empty() ? bm : leafBm;
    const std::string resolvedSpineBm = spineBm.empty() ? bm : spineBm;
    ConfigureBufferModel(simHelper, resolvedLeafBm, resolvedSpineBm, !topologyYaml.empty());
    ValidateThemisPortwiseOverrides(simHelper,
                                    overrideThemisPortwiseSwapOutAlpha,
                                    overrideThemisPortwiseSwapInAlpha,
                                    themisPortwiseSwapOutAlpha,
                                    themisPortwiseSwapInAlpha);
    simHelper.SetRdmaDataTrafficClass(rdmaDataTrafficClass);
    simHelper.SetRdmaWindow(
        static_cast<uint32_t>(ResolveRdmaWindowBdps(rdmaWindowBdps, simHelper)));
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
            BuildAllToAllMatrices(groups, numRounds, messageSizeBytes)));
    }
    else if (workload == "alltoallv")
    {
        AiWorkloadConfig cfg;
        cfg.workloadType = AiWorkloadType::AllToAllV;
        cfg.patternType = AiPatternType::ZipfianIncast;
        cfg.numRounds = numRounds;
        cfg.groups = groups;
        cfg.zipfianIncast.alpha = allToAllVSkew;
        cfg.zipfianIncast.baseSizeBytes = messageSizeBytes;
        cfg.zipfianIncast.randomRankSeed = allToAllVRandomRankSeed;
        cfg.zipfianIncast.includeSelfInDistribution = true;
        simHelper.SetAiWorkloadConfig(cfg);
    }
    else if (workload == "ring")
    {
        AiWorkloadScenario ringScenario;
        ringScenario.workloadType = AiWorkloadType::RingAllReduce;
        ringScenario.groups = groups;
        ringScenario.collective.messageSizeBytes =
            ResolveRingMessageSizeBytes(groups.front().size(), messageSizeBytes);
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

    if (enableTracing)
    {
        simHelper.EnableGlobalStatsTracing();
    }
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
