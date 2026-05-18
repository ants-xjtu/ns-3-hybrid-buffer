#include "topology-config.h"

#include "leaf-spine-sim-helper.h"

#include "ns3/core-module.h"

namespace ns3
{
namespace hb
{

void
ApplyLeafSpineTopologyConfig(LeafSpineSimHelper& helper, const TopologyYamlConfig& config)
{
    NS_ABORT_MSG_IF(config.topology.type != TopologyYamlConfig::Type::LEAF_SPINE,
                    config.sourcePath << ": expected Topology.type=leafSpine");
    const auto& topology = config.topology;
    const auto& links = config.links;

    helper.ConfigTopology(topology.numSpines,
                          topology.numLeaves,
                          topology.serversPerLeaf,
                          DataRate(links.coreRate),
                          DataRate(links.edgeRate),
                          MicroSeconds(links.coreDelayUs),
                          MicroSeconds(links.edgeDelayUs));
    helper.SetMTU(links.mtu);

    const auto& leaf = config.leafTrafficManager;
    TrafficManagerConfig leafConfig = helper.GetLeafConfig();
    leafConfig.nTrafficClass = leaf.nTrafficClass;
    leafConfig.sramBufferSize = leaf.sramBufferSize;
    leafConfig.sramBufferNum = leaf.sramBufferNum;
    leafConfig.dramBufferSize = leaf.dramBufferSize;
    leafConfig.dramBufferNum = leaf.dramBufferNum;
    leafConfig.dramAtomicOpsize = leaf.dramAtomicOpsize;
    leafConfig.dramChannelNum = leaf.dramChannelNum;
    leafConfig.dramClockPeriod = PicoSeconds(leaf.dramClockPeriodPs);
    leafConfig.wcacheChunckSize = leaf.wcacheChunkSize;
    leafConfig.wcacheChunckNum = leaf.wcacheChunkNum;
    leafConfig.dramConfigPath = leaf.dramConfigPath;
    helper.SetLeafConfig(leafConfig);
    helper.SetLeafDownlinkEgressBufferSize(leaf.downlinkEgressBufferSize);
    helper.SetLeafUplinkEgressBufferSize(leaf.uplinkEgressBufferSize);
    helper.SetLeafDownlinkVoqMaxQueueSize(leaf.downlinkVoqMaxQueueSize);
    helper.SetLeafUplinkVoqMaxQueueSize(leaf.uplinkVoqMaxQueueSize);
    helper.SetHostQueueDiscBytes(leaf.hostQueueDiscBytes);

    const auto& spine = config.spineTrafficManager;
    TrafficManagerConfig spineConfig = helper.GetSpineConfig();
    spineConfig.nTrafficClass = spine.nTrafficClass;
    spineConfig.sramBufferSize = spine.sramBufferSize;
    spineConfig.sramBufferNum = spine.sramBufferNum;
    spineConfig.dramBufferSize = spine.dramBufferSize;
    spineConfig.dramBufferNum = spine.dramBufferNum;
    spineConfig.dramAtomicOpsize = spine.dramAtomicOpsize;
    spineConfig.dramChannelNum = spine.dramChannelNum;
    spineConfig.dramClockPeriod = PicoSeconds(spine.dramClockPeriodPs);
    spineConfig.wcacheChunckSize = spine.wcacheChunkSize;
    spineConfig.wcacheChunckNum = spine.wcacheChunkNum;
    spineConfig.dramConfigPath = spine.dramConfigPath;
    helper.SetSpineConfig(spineConfig);
    helper.SetSpineEgressBufferSize(spine.egressBufferSize);
    helper.SetSpineVoqMaxQueueSize(spine.voqMaxQueueSize);
}

} // namespace hb
} // namespace ns3
