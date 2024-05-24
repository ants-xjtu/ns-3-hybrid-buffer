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
 * Authors: Shunlei Yang
 */

/*
 * Network topology
 *
 *         n1            n6
 *            \        /
 *  200Gbps,   \      /   100Gbps,
 *  1ms     .   \    /  . 1ms
 *          .     n0    .
 *          .   /    \  .
 *             /      \
 *            /        \
 *         n5            n10
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: n1-n5 send 1-to-1 traffic to n6-n10. Traffic from n1-n4 is 200Gbps
 *            congested flow to LP queue, n5 starts 200Gbps burst flow to HP queue
 *            when congested flow reaches steady state.
 *            SP scheduling between HP and LP queue.
 */
#include "../helper/fullmesh-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

using namespace ns3;

std::string gBmAlgorithm = "HW";
std::string gPacketFilter = "cs7";
bool gExitOnDrop = false;

Time gEndTime = MilliSeconds(20);

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc824 : public FullmeshStarSimHelper
{
  public:
    StarSimHelperTc824(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc824() override;

    void PausePort();
    void ResumePort();

    void SetupSwitch() override;
    void SetupRouterPacketFilter() override;
    void CreateTopology() override;
};

StarSimHelperTc824::StarSimHelperTc824(std::string simName, Time start, Time stop)
    : FullmeshStarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc824::~StarSimHelperTc824()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc824::CreateTopology()
{
    NS_LOG_FUNCTION(this);
    m_hub = CreateObject<Node>();
    m_spokes.Create(m_nSpokes);

    PointToPointReorderHelper sendP2pHelper;
    sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(m_sendLinkCapacity));
    sendP2pHelper.SetChannelAttribute("Delay", TimeValue(m_sendLinkDelay));
    sendP2pHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(m_reorderQueueSize));
    sendP2pHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    PointToPointReorderHelper recvP2pHelper;
    recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate(m_recvLinkCapacity)));
    recvP2pHelper.SetChannelAttribute("Delay", TimeValue(m_recvLinkDelay));
    recvP2pHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(m_reorderQueueSize));
    recvP2pHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    NS_LOG_LOGIC("Install links");
    // Two 400Gbps and two 200Gbps and 8 100Gbps.
    for (uint32_t i = 0; i < m_nReceivers; ++i)
    {
        if (i == 2) {
            recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("200Gbps")));
        }
        else if (i == 4) {
            recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("100Gbps")));
        }
        NetDeviceContainer nd = recvP2pHelper.Install(m_hub, m_spokes.Get(i), false);
        m_hubDevices.Add(nd.Get(0));
        m_spokeDevices.Add(nd.Get(1));
    }

    for (uint32_t i = m_nReceivers; i < m_nSpokes; ++i)
    {
        if (i == m_nReceivers + 2) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("200Gbps")));
        }
        else if (i == m_nReceivers + 4) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("100Gbps")));
        }
        NetDeviceContainer nd = sendP2pHelper.Install(m_hub, m_spokes.Get(i), false);
        m_hubDevices.Add(nd.Get(0));
        m_spokeDevices.Add(nd.Get(1));
    }
 
    NS_LOG_LOGIC("Install Internet stack");
    InternetStackHelper stackHelper;
    stackHelper.Install(m_hub);
    stackHelper.Install(m_spokes);

    NS_LOG_LOGIC("Assign addresses");
    Ipv4AddressHelper addrHelper("10.1.1.0", "255.255.255.0");
    for (uint32_t i = 0; i < m_spokes.GetN(); ++i)
    {
        m_hubInterfaces.Add(addrHelper.Assign(m_hubDevices.Get(i)));
        m_spokeInterfaces.Add(addrHelper.Assign(m_spokeDevices.Get(i)));
        addrHelper.NewNetwork();
    }
}

void
StarSimHelperTc824::SetupSwitch()
{
    StarSimHelper::SetupSwitch();
    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
    mmu->SetMemType(SwitchMmu::ONOFFCHIP);
    if ("HW" == gBmAlgorithm || "FLOWTYPEORIENTED" == gBmAlgorithm || gBmAlgorithm == "YSL")
    {
        Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(gBmAlgorithm));
    }
    else
    {
        NS_ABORT_MSG("Unknown BM Algorithm: " << gBmAlgorithm);
    }

    // Set port rate type
    for (uint32_t port = 0; port < 2; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps800);
    }
    for (uint32_t port = 2; port < 4; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps400);
    }
    for (uint32_t port = 4; port < m_nReceivers; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps100);
    }
}

void
StarSimHelperTc824::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    if ("be" == gPacketFilter) {
        SetupRouterPacketFilterBE();
    }
    else if ("cs7" == gPacketFilter) {
        SetupRouterPacketFilterCS7();
    }
    else if ("8cos" == gPacketFilter) {
        SetupRouterPacketFilter8COS();
        Set8Cos();
    }
    else {
        NS_ABORT_MSG("Unknown Packet Filter: " << gPacketFilter);
    }
}

void
StarSimHelperTc824::PausePort()
{
    std::cout << "LinkDown: " << Simulator::Now().GetMicroSeconds() << std::endl;
    for (uint32_t i = 0; i < m_nReceivers; ++i)
    {
        // pause all the port.
        Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
        Ptr<NetDevice> dev = m_hubDevices.Get(i);
        Ptr<PointToPointReorderNetDevice> reorder =
            StaticCast<PointToPointReorderNetDevice>(dev);
        reorder->PausePort();

        // // get ndqi start
        // Ptr<NetDeviceQueueInterface> ndqi = dev->GetObject<NetDeviceQueueInterface>();
        // for (uint32_t k = 0; k < (uint32_t)ndqi->GetNTxQueues(); ++k)
        // {
        //     Ptr<NetDeviceQueue> q = ndqi->GetTxQueue(k);
        //     q->Stop();
        // }
    }
}

void
StarSimHelperTc824::ResumePort()
{
    std::cout << "LinkUp: " << Simulator::Now().GetMicroSeconds() << std::endl;
    for (uint32_t i = 0; i < m_nReceivers; ++i)
    {
        // resume all the port.
        Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
        Ptr<NetDevice> dev = m_hubDevices.Get(i);
        Ptr<PointToPointReorderNetDevice> reorder =
            StaticCast<PointToPointReorderNetDevice>(dev);
        // get link up.
        reorder->ResumePort();

        // // get ndqi start
        // Ptr<NetDeviceQueueInterface> ndqi = dev->GetObject<NetDeviceQueueInterface>();
        // for (uint32_t k = 0; k < (uint32_t)ndqi->GetNTxQueues(); ++k)
        // {
        //     Ptr<NetDeviceQueue> q = ndqi->GetTxQueue(k);
        //     q->Wake();
        // }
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
    cmd.AddValue("bm", "The buffer management algorithm", gBmAlgorithm);
    cmd.AddValue("pf", "The router packet filter strategy: be, cs7, 8cos", gPacketFilter);

    uint64_t flowSize = 1500;
    uint64_t burstNum = 1;

    cmd.AddValue("FlowSize", "The Packet Size of a fullmesh flow", flowSize);
    cmd.AddValue("BurstNum", "The Fullmesh burstnum.", burstNum);
    cmd.AddValue("ExitOnDrop", "Enable exit on drop.", gExitOnDrop);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 24;
    uint32_t numReceivers = 12;
    DataRate recvLinkCapacity = DataRate("400Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("400Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    Time pauseStartTime = MilliSeconds(5);

    hb::StarSimHelperTc824 simHelper("test5-tc8-24-"+gPacketFilter+"-"+gBmAlgorithm+"-"+
                                     std::to_string(flowSize)+"-"+std::to_string(burstNum),
                                     Seconds(0), gEndTime);
    simHelper.SetReorderQueueSize(QueueSize("1p"));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    if (gExitOnDrop) simHelper.EnableExitOnDrop();

    simHelper.EnableHbmThroughputTracing();
    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    simHelper.EnableQueueUsageTracing();
    simHelper.EnableWCacheThroughputTracing();
    simHelper.EnableSramThroughputTracing();
    simHelper.EnableQueueWCacheTracing();
    simHelper.EnableQueueSramTracing();
    simHelper.EnableQueueHbmTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    std::vector<std::vector<int>> burstSize = {{1, 1}, {1, 1}, {1, 1, 1, 1, 1, 1, 1, 1}};
    for (uint32_t i = 0; i < burstSize.size(); i++)
    {
        for (uint32_t j = 0; j < burstSize[i].size(); j++)
        {
            burstSize[i][j] = burstSize[i][j] * burstNum;
        }
    }

    std::vector<std::vector<int>> fullmeshSocketIndex = {{0, 1}, {2, 3}, {4, 5, 6, 7, 8, 9, 10, 11}};
    simHelper.SetUpFullMeshTraffic(&fullmeshSocketIndex, &burstSize);

    simHelper.SetPktSize(flowSize);

    // Pause Port.
    Simulator::Schedule(pauseStartTime, &ns3::hb::StarSimHelperTc824::PausePort, &simHelper);

    // Resume Port.
    Simulator::Schedule(pauseStartTime + MilliSeconds(1), &ns3::hb::StarSimHelperTc824::ResumePort, &simHelper);

    simHelper.Run();

    return 0;
}
