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
 * Authors: Guangyu Peng
 */

#include "../helper/fullmesh-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/random-variable-stream.h"

using namespace ns3;

std::string gBmAlgorithm = "HW";
std::string gPacketFilter = "cs7";
uint64_t flowSize = 512;
uint64_t burstNum = 1;
bool gExitOnDrop = false;

Time gEndTime = MilliSeconds(20);

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc801 : public FullmeshStarSimHelper
{
  public:
    StarSimHelperTc801(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc801() override;

    void SetupSwitch() override;
    void SetupRouterPacketFilter() override;
};

StarSimHelperTc801::StarSimHelperTc801(std::string simName, Time start, Time stop)
    : FullmeshStarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc801::~StarSimHelperTc801()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc801::SetupSwitch()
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
    for (uint32_t port = 0; port < m_nReceivers; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps100);
    }
}

void
StarSimHelperTc801::SetupRouterPacketFilter()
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
    cmd.AddValue("FlowSize", "The Packet Size of a fullmesh flow", flowSize);
    cmd.AddValue("BurstNum", "The Fullmesh burstnum.", burstNum);
    cmd.AddValue("ExitOnDrop", "Enable exit on drop.", gExitOnDrop);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 64;
    uint32_t numReceivers = 32;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("100Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc801 simHelper("test5-tc8-01-"+gPacketFilter+"-"+gBmAlgorithm+"-"+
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

    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    // Generate random start time. By default, the RandomVariableStream is seeded with a fixed
    // global seed, so the generated random numbers are pseudo random numbers by default.
    Ptr<UniformRandomVariable> rvStartTime = CreateObject<UniformRandomVariable>();
    rvStartTime->SetAttribute("Min", DoubleValue(0.0));   // 0us
    rvStartTime->SetAttribute("Max", DoubleValue(100.0)); // 100us

    std::vector<uint32_t> randomValues;
    for (uint32_t i = 0; i < 32; i++)
    {
        randomValues.push_back(rvStartTime->GetInteger());
    }

    std::vector<std::vector<int>> burstSize = {{1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                1, 1}};
    for (uint32_t i = 0; i < burstSize.size(); i++)
    {
        for (uint32_t j = 0; j < burstSize[i].size(); j++)
        {
            burstSize[i][j] = burstSize[i][j] * burstNum;
        }
    }

    std::vector<std::vector<int>> fullmeshSocketIndex = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                                                          10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
                                                          20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
                                                          30, 31}};
    simHelper.SetUpFullMeshTraffic(&fullmeshSocketIndex, &burstSize);

    // Generate fullmesh start time vector, and set it.
    std::vector<std::vector<Time>> fullmeshStartTime(fullmeshSocketIndex.size());
    uint32_t startTimeCnt = 0;
    for (uint32_t i = 0; i < fullmeshSocketIndex.size(); i++)
    {
        for (uint32_t j = 0; j < fullmeshSocketIndex[i].size(); j++)
        {
            fullmeshStartTime[i].push_back(MicroSeconds(randomValues[startTimeCnt]));
            startTimeCnt++;
        }
    }
    simHelper.SetUpFullMeshStartTime(&fullmeshStartTime);

    simHelper.SetPktSize(flowSize);

    simHelper.Run();

    return 0;
}
