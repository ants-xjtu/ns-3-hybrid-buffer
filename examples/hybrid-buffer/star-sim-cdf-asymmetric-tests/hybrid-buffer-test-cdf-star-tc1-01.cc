/*
 * Copyright (c) 2022 Xi'an Jiaotong University
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Authors: Yuqi Liu <liuyuqi526@126.com>
 */

/*
 * Network topology
 *
 *    120Gb/s, 1ms  100Gb/s, 1ms
 * n1 ---------- n0 ----------- n2
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: 120Gbps burst UDP flows to n2, HP queue
 */
#include "../helper/star-sim-cdf-asymmetric-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

using namespace ns3;

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimCDFHelperTc101 : public StarSimCDFAsymmetricHelper
{
  public:
    StarSimCDFHelperTc101(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimCDFHelperTc101() override;
};

StarSimCDFHelperTc101::StarSimCDFHelperTc101(std::string simName, Time start, Time stop)
    : StarSimCDFAsymmetricHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimCDFHelperTc101::~StarSimCDFHelperTc101()
{
    NS_LOG_FUNCTION(this);
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    // LogComponentEnable("HybridBufferTest", LOG_LEVEL_ALL);
    // LogComponentEnable("SimHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("StarSimHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("SwitchMmu", LOG_LEVEL_ALL);
    // LogComponentEnable("OffChipBuffer", LOG_LEVEL_ALL);
    // LogComponentEnable("PointToPointReorderNetDevice", LOG_LEVEL_ALL);
    // LogComponentEnable("PointToPointReorderHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("PrioQueueDisc", ns3::LOG_LEVEL_ALL);
    // LogComponentEnable("DrrQueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("FifoQueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("QueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("FiveTuplePacketFilter", LOG_LEVEL_ALL);
    // LogComponentEnable("TrafficControlLayer", LOG_LEVEL_ALL);
    // LogComponentEnable("PacketSink", LOG_LEVEL_ALL);

    std::string csvFile;
    double load = 0.85;
    uint64_t trafficDuration = 20;
    std::string BM = "YSL";

    CommandLine cmd(__FILE__);
    cmd.AddValue("CDFFilePath", "CDFFilePath.", csvFile);
    cmd.AddValue("CDFNormalload", "CDFload.", load);
    cmd.AddValue("TrafficDuration", "trafficDuration.", trafficDuration);
    cmd.AddValue("BM", "BM", BM);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 28;
    uint32_t numReceivers = 14;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("110Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimCDFHelperTc101 simHelper("test-tc1-01", MilliSeconds(0), MilliSeconds(100));
    Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(BM));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    std::cout << "The traffic cdf file is " << csvFile 
              << " the load is " << load 
              << " and the trafficduration is Millisecond " << trafficDuration 
              << std::endl;
    // use the fundamental traffic set.
    simHelper.ConfigTraffic(load, csvFile, MilliSeconds(trafficDuration));
    simHelper.ConfigCDFTraffic(numReceivers, MilliSeconds(0));
    simHelper.ConfigTransport("tcp", "ns3::TcpNewReno");

    simHelper.EnableHbmThroughputTracing();
    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    simHelper.EnableWCacheThroughputTracing();
    simHelper.EnableSramThroughputTracing();
    simHelper.EnableQueueWCacheTracing();
    simHelper.EnableQueueSramTracing();
    simHelper.EnableQueueHbmTracing();
    simHelper.EnableQueueUsageTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    simHelper.Run();

    return 0;
}
