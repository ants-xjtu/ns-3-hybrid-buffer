#include "topology-config.h"

#include "star-sim-base.h"

#include "ns3/core-module.h"

namespace ns3
{
namespace hb
{

void
ApplyStarTopologyConfig(StarSimBase& helper, const TopologyYamlConfig& config)
{
    NS_ABORT_MSG_IF(config.topology.type != TopologyYamlConfig::Type::STAR,
                    config.sourcePath << ": expected Topology.type=star");
    const auto& links = config.links;
    const auto& tm = config.starTrafficManager;

    helper.ConfigTopology(config.topology.numHosts,
                          DataRate(links.hostToSwitchRate),
                          DataRate(links.switchToHostRate),
                          MicroSeconds(links.delayUs));
    helper.SetMTU(links.mtu);
    helper.SetHostQueueDiscBytes(tm.hostQueueDiscBytes);

    TrafficManagerConfig routerConfig = helper.GetRouterConfig();
    routerConfig.nTrafficClass = tm.nTrafficClass;
    routerConfig.sramBufferSize = tm.sramBufferSize;
    routerConfig.sramBufferNum = tm.sramBufferNum;
    routerConfig.dramBufferSize = tm.dramBufferSize;
    routerConfig.dramBufferNum = tm.dramBufferNum;
    routerConfig.dramAtomicOpsize = tm.dramAtomicOpsize;
    routerConfig.dramChannelNum = tm.dramChannelNum;
    routerConfig.dramClockPeriod = PicoSeconds(tm.dramClockPeriodPs);
    routerConfig.wcacheChunckSize = tm.wcacheChunkSize;
    routerConfig.wcacheChunckNum = tm.wcacheChunkNum;
    routerConfig.egressBufferSize = tm.egressBufferSize;
    routerConfig.dramConfigPath = tm.dramConfigPath;
    helper.SetRouterConfig(routerConfig);
    helper.SetRouterVoqMaxQueueSize(tm.maxVOQSize);
}

} // namespace hb
} // namespace ns3
