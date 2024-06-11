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

class StarSimHelperTc205 : public StarSimHelper
{
  public:
    StarSimHelperTc205(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc205() override;

    void SetupRouterPacketFilter() override;
};

StarSimHelperTc205::StarSimHelperTc205(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc205::~StarSimHelperTc205()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc205::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        std::vector<uint8_t> priCls(32, 0);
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
            std::vector<uint8_t> qCls(32, 0);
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

    CommandLine cmd(__FILE__);
    std::string BM = "YSL";
    cmd.AddValue("BM", "BM", BM);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 30;
    uint32_t numReceivers = 15;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("200Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc205 simHelper("test3-tc2-05", Seconds(0), Seconds(1.002));
    Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(BM));
    Config::SetDefault("ns3::SwitchMmu::ReorderBufferSize", UintegerValue(20L<<10));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    // big burst
    for (uint32_t recvId = 0; recvId < 5; recvId++)
    {
        // listtle burst.
        uint32_t sendId = recvId + numReceivers;
        simHelper.AddFlow(sendId, recvId, Seconds(0), Seconds(0.002), sendLinkCapacity, 0,
                          "ns3::ConstantRandomVariable[Constant=0.0005]",
                          "ns3::ConstantRandomVariable[Constant=0.0005]");
    }

    // normal flow.
    for (uint32_t recvId = 5; recvId < 15; recvId++)
    {
        // big burst.
        uint32_t sendId = recvId + numReceivers;
        simHelper.AddFlow(sendId, recvId, Seconds(0), Seconds(0.00005), DataRate("120Gbps"));
        simHelper.AddFlow(sendId, recvId, Seconds(0.00005), Seconds(0.002), recvLinkCapacity);
    }

    // for (uint32_t recvId = 20; recvId < numReceivers; recvId++)
    // {
    //     // background flow.
    //     uint32_t sendId = recvId + numReceivers;
    //     simHelper.AddFlow(sendId, recvId, Seconds(0.9993), Seconds(0.9997), recvLinkCapacity, 0);
    //     simHelper.AddFlow(sendId, recvId, Seconds(0.9997), Seconds(1.002), DataRate("99Gbps"), 0);
    // }

    simHelper.EnableHbmThroughputTracing(MicroSeconds(10));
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
