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
#include "../helper/topology-config.h"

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

class StarSimHelperTc104 : public StarSimHelper
{
  public:
    StarSimHelperTc104(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc104() override;

    void SetupRouterPacketFilter() override;
};

StarSimHelperTc104::StarSimHelperTc104(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc104::~StarSimHelperTc104()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc104::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t dport = 0; dport <= 65535; dport++)
        {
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
    uint32_t nHost = 0;
    std::string simName = "star-sim-test-04";
    std::string bm = "DT";
    std::string outputDir;
    std::string topologyYaml =
        "examples/hybrid-buffer/star-sim-motivation-tests/scenarios/"
        "topologyMotivation01.yaml";
    bool selfTest = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest",
                 "Validate scenario configuration without running the simulation.",
                 selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("nHost", "Optional host count; must match TopologyYaml", nHost);
    cmd.AddValue("bm", "Type of buffer management scheme", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);

    cmd.Parse(argc, argv);

    const auto topologyConfig = hb::LoadTopologyYaml(topologyYaml);
    NS_ABORT_MSG_IF(nHost != 0 && nHost != topologyConfig.topology.numHosts,
                    "nHost conflicts with TopologyYaml; use a different topology YAML");
    NS_ABORT_MSG_IF(topologyConfig.topology.numHosts < 16,
                    "This scenario requires at least 16 hosts");
    NS_ABORT_MSG_IF(topologyConfig.starTrafficManager.nTrafficClass < 8,
                    "This scenario requires traffic class 7");

    Time measureWindow = MicroSeconds(1);

    hb::StarSimHelperTc104 simHelper(simName, MilliSeconds(0), MilliSeconds(1));
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }

    hb::ApplyStarTopologyConfig(simHelper, topologyConfig);

    if (simHelper.ConfigureDtVariant(bm))
    {
    }
    else if (simHelper.ConfigureBbmVariant(bm))
    {
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::OCCAMY);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::PUSHOUT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
    }
    else if (strcasecmp(bm.c_str(), "dt-1s") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);

        simHelper.AddProtectedQueue(0, 7);
    }
    else if (strcasecmp(bm.c_str(), "dt-2s") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);

        simHelper.AddProtectedQueue(0, 7);
        simHelper.AddProtectedQueue(1, 7);
    }
    else if (strcasecmp(bm.c_str(), "dt-3s") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);

        simHelper.AddProtectedQueue(0, 7);
        simHelper.AddProtectedQueue(1, 7);
        simHelper.AddProtectedQueue(2, 7);
    }
    else
    {
        // fallback to default router BM config
    }

    // Four independent incast groups, each with two 100 Gbps senders to one 100 Gbps receiver.
    uint32_t RecvNode = 8;
    uint32_t incastSendNode = 2;
    uint32_t incastRecvNode = 4;
    uint32_t srcId = RecvNode;

    // burst
    for (uint32_t dstId = 0; dstId < incastRecvNode; dstId++)
    {
        for (uint32_t i = 0; i < incastSendNode; i++)
        {
            simHelper.AddFlow(srcId,
                              dstId,
                              MicroSeconds(0),
                              MicroSeconds(50),
                              DataRate("100Gbps"));
            std::cout << "add flow from server " << srcId << " to server " << dstId << std::endl;
            srcId++;
        }
    }

    std::vector<uint32_t> tracePorts;
    for (uint32_t port = 0; port < RecvNode; port++)
    {
        tracePorts.push_back(port);
    }
    simHelper.SetTracePorts(tracePorts);

    // trace
    simHelper.EnableAllTracing(measureWindow);

    if (!selfTest)
    {
        simHelper.Run();
    }

    return 0;
}
