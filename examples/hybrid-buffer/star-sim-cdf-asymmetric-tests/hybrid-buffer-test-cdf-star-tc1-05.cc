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
 *         n1            n11
 *            \        /
 *  200Gbps,   \      /   100Gbps,
 *  1ms     .   \    /  . 1ms
 *          .     n0    .
 *          .   /    \  .
 *             /      \
 *            /        \
 *         n10           n20
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: n1-n10 send 1-to-1 traffic to n11-n20. Flows are sent at
 *            120Gbps to HP queue.
 *            SP scheduling between HP and LP queue.
 */
#include "../helper/star-sim-helper.h"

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

class StarSimHelperTc105 : public StarSimHelper
{
  public:
    StarSimHelperTc105(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc105() override;

    void SetupRouterPacketFilter() override;
};

StarSimHelperTc105::StarSimHelperTc105(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc105::~StarSimHelperTc105()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc105::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        std::vector<uint8_t> priCls(20, 0);
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
        {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        m_spokeInterfaces.GetAddress(sid),
                                        m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                        Ipv4Mask::GetOnes(),
                                        Ipv4Mask::GetOnes(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        priCls[sid - m_nReceivers]);
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (hp)
            std::vector<uint8_t> qCls(20, 0);
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
            {
                l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                          m_spokeInterfaces.GetAddress(sid),
                                          m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                          Ipv4Mask::GetOnes(),
                                          Ipv4Mask::GetOnes(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          qCls[sid - m_nReceivers]);
            }
            l2Qdisc->AddPacketFilter(l2Filter);
        }
    }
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

    uint32_t numSpokes = 40;
    uint32_t numReceivers = 20;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("200Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc105 simHelper("test-tc1-05", Seconds(0), Seconds(1.008));
    Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(BM));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    for (uint32_t recvId = 0; recvId < numReceivers; recvId++)
    {
        uint32_t sendId = recvId + numReceivers;
        if (recvId >= 8)
        {
            simHelper.AddFlow(sendId, recvId, Seconds(1.0000), Seconds(1.0006), DataRate("100Gbps"));
            simHelper.AddFlow(sendId, recvId, Seconds(1.0006), Seconds(1.0009), DataRate("110Gbps"));
            simHelper.AddFlow(sendId, recvId, Seconds(1.0009), Seconds(1.008), DataRate("100Gbps"));
        }
        else
        {
            simHelper.AddFlow(sendId, recvId, Seconds(1), Seconds(1.008), DataRate("180Gbps"), 0,
                             "ns3::ConstantRandomVariable[Constant=0.0005]",
                             "ns3::ConstantRandomVariable[Constant=0.0005]",
                             1500);
        }
    }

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
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    simHelper.Run();

    return 0;
}
