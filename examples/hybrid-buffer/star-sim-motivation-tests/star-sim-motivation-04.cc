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
 * Authors: Tang Tang <tangtang021031@gmail.com>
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

class StarSimHelperTc107 : public StarSimHelper
{
  public:
    StarSimHelperTc107(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc107() override;
    
    void SetupRouterPacketFilter() override;
};

StarSimHelperTc107::StarSimHelperTc107(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc107::~StarSimHelperTc107()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc107::SetupRouterPacketFilter() // priority 0
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        
        // rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
        //                             Ipv4Address::GetZero(),
        //                             Ipv4Address("10.1.2.2"),
        //                             Ipv4Mask::GetZero(),
        //                             Ipv4Mask::GetOnes(),
        //                             0,
        //                             0xffff,
        //                             0,
        //                             0xffff,
        //                             0);

        // rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
        //                             Ipv4Address::GetZero(),
        //                             Ipv4Address("10.1.3.2"),
        //                             Ipv4Mask::GetZero(),
        //                             Ipv4Mask::GetOnes(),
        //                             0,
        //                             0xffff,
        //                             0,
        //                             0xffff,
        //                             7);
        
        for (uint32_t dport = 0; dport <= 65535; dport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetZero(),
                                        Ipv4Address::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        dport,
                                        dport,
                                        7);
        }
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    // config time
    Time::SetResolution(Time::PS);
    
    // config router
    uint32_t nHost = 32;
    std::string simName = "star-sim-test-07";
    std::string bm = "DT";
    std::string outputDir;
    bool selfTest = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("nHost", "Number of router ports", nHost);
    cmd.AddValue("bm", "Type of buffer management scheme", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);

    cmd.Parse(argc, argv);

    if (selfTest)
    {
        return 0;
    }

    // config topo
    DataRate recvLinkCapacity = DataRate("100Gbps");
    DataRate sendLinkCapacity = DataRate("100Gbps");
    Time linkDelay = MicroSeconds(1);
    Time measureWindow = MicroSeconds(1);

    // config flow
    std::string burstOnTime = "ns3::ConstantRandomVariable[Constant=0.000030]";
    std::string burstOffTime = "ns3::ConstantRandomVariable[Constant=0.000150]";

    hb::StarSimHelperTc107 simHelper(simName, MilliSeconds(0), MilliSeconds(10));
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }

    simHelper.ConfigTopology(nHost,
                             recvLinkCapacity,
                             sendLinkCapacity,
                             linkDelay);

    simHelper.SetDramClockPeriod(PicoSeconds(1250)); // 1.25ns 
    simHelper.SetMTU(1000);

    if (strcasecmp(bm.c_str(), "dt-evict") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    } else if (strcasecmp(bm.c_str(), "bbm") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
    } else if (strcasecmp(bm.c_str(), "occamy") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::OCCAMY);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    } else if (strcasecmp(bm.c_str(), "pushout") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::PUSHOUT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    } else if (strcasecmp(bm.c_str(), "dt-spill") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
    } else if (strcasecmp(bm.c_str(), "dt-1s") == 0) {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);

        simHelper.AddProtectedQueue(1, 7);
    } else {
        // fallback to default router BM config
    }

    // Add flow (2 incast receivers, 6 stable receivers)
    uint32_t recvNode = 8;
    uint32_t incastRecvNode = 2;
    uint32_t burstSendNode = 6;
    uint32_t srcId = recvNode;

    for (uint32_t i = 0; i < burstSendNode; i++)
    {
        simHelper.AddFlow(srcId,
                          1,
                          MicroSeconds(0),
                          MicroSeconds(1000),
                          DataRate("100Gbps"),
                          0,
                          burstOnTime,
                          burstOffTime);
        std::cout << "add flow from server " << srcId << " to server 1" << std::endl;
        srcId++;
    }

    for (uint32_t i = 0; i < burstSendNode; i++)
    {
        simHelper.AddFlow(srcId,
                          0,
                          MicroSeconds(0),
                          MicroSeconds(1000),
                          DataRate("100Gbps"),
                          0,
                          burstOnTime,
                          burstOffTime);
        std::cout << "add flow from server " << srcId << " to server 0" << std::endl;
        srcId++;
    }

    for (uint32_t dstId = incastRecvNode; dstId < recvNode; dstId++)
    {
        simHelper.AddFlow(srcId, dstId, MicroSeconds(0), MicroSeconds(2000), DataRate("100Gbps"));
        std::cout << "add flow from server " << srcId << " to server " << dstId << std::endl;
        srcId++;
    }

    std::vector<uint32_t> tracePorts;
    for (uint32_t port = 0; port < recvNode; port++)
    {
        tracePorts.push_back(port);
    }
    simHelper.SetTracePorts(tracePorts);

    // trace
    simHelper.EnableAllTracing(measureWindow);

    simHelper.Run();

    return 0;
}
