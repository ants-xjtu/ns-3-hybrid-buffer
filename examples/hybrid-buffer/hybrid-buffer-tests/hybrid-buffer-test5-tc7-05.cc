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

#include "../helper/fullmesh-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

using namespace ns3;

std::string gBmAlgorithm = "HW";
std::string gPacketFilter = "8cos";
bool gExitOnDrop = false;

Time gEndTime = MilliSeconds(20);
uint32_t copyTimeGap = 0;  // nanosecond.

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc705 : public FullmeshStarSimHelper
{
  public:
    StarSimHelperTc705(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc705() override;

    void CreateTopology() override;
    void SetupSwitch() override;
    void SetupRouterPacketFilter() override;
};

StarSimHelperTc705::StarSimHelperTc705(std::string simName, Time start, Time stop)
    : FullmeshStarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc705::~StarSimHelperTc705()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc705::CreateTopology()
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
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("2Gbps")));
        }
        else if (i == m_nReceivers + 4) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("1Gbps")));
        }
        NetDeviceContainer nd = sendP2pHelper.Install(m_hub, m_spokes.Get(i), false);

        // enable multicast.
        nd.Get(0)->SetAttribute("EnableMulticast", BooleanValue(true));
        nd.Get(0)->SetAttribute("MulticastCopyTime", TimeValue(NanoSeconds(copyTimeGap)));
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
StarSimHelperTc705::SetupSwitch()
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
StarSimHelperTc705::SetupRouterPacketFilter()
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

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    CommandLine cmd(__FILE__);
    cmd.AddValue("bm", "The buffer management algorithm", gBmAlgorithm);
    cmd.AddValue("pf", "The router packet filter strategy: be, cs7, 8cos", gPacketFilter);

    uint64_t flowSize = 1500;
    uint64_t burstNum = 1;

    // the eFIC only need the flow size, but for the uniform of name pattern
    // here we conserve the burstNum arg, but will never ever be used in this script.
    cmd.AddValue("FlowSize", "The Packet Size of a fullmesh flow", flowSize);
    cmd.AddValue("BurstNum", "The Fullmesh burstnum.", burstNum);
    cmd.AddValue("ExitOnDrop", "Enable exit on drop.", gExitOnDrop);
    cmd.AddValue("CopyTimeGap", "The eFIC Copy Time Gap", copyTimeGap);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 24;
    uint32_t numReceivers = 12;
    DataRate recvLinkCapacity = DataRate("400Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("4Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc705 simHelper("test5-tc7-05-"+gPacketFilter+"-"+gBmAlgorithm+"-"+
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
    for (uint32_t port = 0; port < numReceivers; port++)
    {
        for (uint32_t pri = 0; pri < 2; pri++)
        {
            for (uint32_t queue = 0; queue < 8; queue++)
            {
                simHelper.AddQueueToCheckDrop(port, pri, queue);
            }
        }
    }

    // Basic Tracing
    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    // Sram Wcache Hbm Tracing
    // simHelper.EnableHbmThroughputTracing();
    // simHelper.EnableWCacheThroughputTracing();
    // simHelper.EnableSramThroughputTracing();
    // simHelper.EnableQueueWCacheTracing();
    // simHelper.EnableQueueSramTracing();
    // simHelper.EnableQueueHbmTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    // generate the random start time seed.
    // Generate random start time. By default, the RandomVariableStream is seeded with a fixed
    // global seed, so the generated random numbers are pseudo random numbers by default.
    Ptr<UniformRandomVariable> rvStartTime = CreateObject<UniformRandomVariable>();
    rvStartTime->SetAttribute("Min", DoubleValue(0.0));   // 0us
    rvStartTime->SetAttribute("Max", DoubleValue(100.0)); // 100us

    std::vector<std::vector<int>> burstSize = {{1, 1}, {1, 1}, {1, 1, 1, 1, 1, 1, 1, 1}};
    for (uint32_t i = 0; i < burstSize.size(); i++)
    {
        for (uint32_t j = 0; j < burstSize[i].size(); j++)
        {
            burstSize[i][j] = burstSize[i][j] * burstNum;
        }
    }

    std::vector<std::vector<Time>> randomStart(burstSize.size());
    for (uint32_t i = 0; i < burstSize.size(); i++)
    {
        for (uint32_t j = 0; j < burstSize[i].size(); j++)
        {
            randomStart[i].push_back(MicroSeconds(rvStartTime->GetInteger()));
            std::cout << "fullmesh group: " << i << " host: " << j << " will send his first pkt in " << randomStart[i][j] << std::endl;
        }
    }
    simHelper.SetUpFullMeshStartTime(&randomStart);

    std::vector<std::vector<int>> fullmeshSocketIndex = {{0, 1}, {2, 3}, {4, 5, 6, 7, 8, 9, 10, 11}};
    simHelper.SetUpFullMeshTraffic(&fullmeshSocketIndex, &burstSize);
    std::vector<std::vector<int>> fullmeshSocketSendIndex = {{12, 13}, {14, 15}, {16, 17, 18, 19, 20, 21, 22, 23}};
    simHelper.SetUpFullMeshSender(&fullmeshSocketSendIndex);

    simHelper.SetPktSize(flowSize);

    simHelper.Run();

    return 0;
}
