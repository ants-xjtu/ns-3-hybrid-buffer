#ifndef HYBRID_BUFFER_TOPOLOGY_CONFIG_H
#define HYBRID_BUFFER_TOPOLOGY_CONFIG_H

#include <cstdint>
#include <string>

namespace ns3
{
namespace hb
{

class StarSimBase;
class LeafSpineSimHelper;

struct TopologyYamlConfig
{
    enum class Type
    {
        STAR,
        LEAF_SPINE
    };

    struct Topology
    {
        Type type;
        uint32_t numHosts = 0;
        uint32_t numSpines = 0;
        uint32_t numLeaves = 0;
        uint32_t serversPerLeaf = 0;
    };

    struct Links
    {
        std::string hostToSwitchRate;
        std::string switchToHostRate;
        std::string coreRate;
        std::string edgeRate;
        uint32_t delayUs = 0;
        uint32_t coreDelayUs = 0;
        uint32_t edgeDelayUs = 0;
        uint32_t mtu = 1500;
    };

    struct StarTrafficManager
    {
        uint32_t nTrafficClass = 0;
        uint32_t sramBufferSize = 0;
        uint32_t sramBufferNum = 0;
        uint32_t dramBufferSize = 0;
        uint32_t dramBufferNum = 0;
        uint32_t dramAtomicOpsize = 0;
        uint32_t dramChannelNum = 0;
        uint64_t dramClockPeriodPs = 0;
        uint32_t wcacheChunkSize = 0;
        uint32_t wcacheChunkNum = 0;
        uint64_t egressBufferSize = 0;
        uint64_t maxVOQSize = 0;
        uint64_t hostQueueDiscBytes = 0;
        std::string dramConfigPath;
    };

    struct LeafTrafficManager
    {
        uint32_t nTrafficClass = 0;
        uint32_t sramBufferSize = 0;
        uint32_t sramBufferNum = 0;
        uint32_t dramBufferSize = 0;
        uint32_t dramBufferNum = 0;
        uint32_t dramAtomicOpsize = 0;
        uint32_t dramChannelNum = 0;
        uint64_t dramClockPeriodPs = 0;
        uint32_t wcacheChunkSize = 0;
        uint32_t wcacheChunkNum = 0;
        uint64_t downlinkEgressBufferSize = 0;
        uint64_t uplinkEgressBufferSize = 0;
        uint64_t downlinkVoqMaxQueueSize = 0;
        uint64_t uplinkVoqMaxQueueSize = 0;
        uint64_t hostQueueDiscBytes = 0;
        std::string dramConfigPath;
    };

    struct SpineTrafficManager
    {
        uint32_t nTrafficClass = 0;
        uint32_t sramBufferSize = 0;
        uint32_t sramBufferNum = 0;
        uint32_t dramBufferSize = 0;
        uint32_t dramBufferNum = 0;
        uint32_t dramAtomicOpsize = 0;
        uint32_t dramChannelNum = 0;
        uint64_t dramClockPeriodPs = 0;
        uint32_t wcacheChunkSize = 0;
        uint32_t wcacheChunkNum = 0;
        uint64_t egressBufferSize = 0;
        uint64_t voqMaxQueueSize = 0;
        std::string dramConfigPath;
    };

    std::string sourcePath;
    Topology topology;
    Links links;
    StarTrafficManager starTrafficManager;
    LeafTrafficManager leafTrafficManager;
    SpineTrafficManager spineTrafficManager;
};

TopologyYamlConfig LoadTopologyYaml(const std::string& path);

void ApplyStarTopologyConfig(StarSimBase& helper, const TopologyYamlConfig& config);
void ApplyLeafSpineTopologyConfig(LeafSpineSimHelper& helper, const TopologyYamlConfig& config);

} // namespace hb
} // namespace ns3

#endif
