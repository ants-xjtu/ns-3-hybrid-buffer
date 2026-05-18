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

class StarSimHelperTc103 : public StarSimHelper
{
  public:
    StarSimHelperTc103(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc103() override;
};

StarSimHelperTc103::StarSimHelperTc103(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc103::~StarSimHelperTc103()
{
    NS_LOG_FUNCTION(this);
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    // config time
    Time::SetResolution(Time::PS);

    // config router
    uint32_t nHost = 8;
    std::string simName = "star-sim-test-03";
    std::string bm = "DT";
    std::string outputDir;
    std::string topologyYaml = "";
    bool selfTest = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("nHost", "Number of router ports", nHost);
    cmd.AddValue("bm", "Type of buffer management scheme", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("TopologyYaml", "Topology/links/TrafficManager YAML file.", topologyYaml);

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

    hb::StarSimHelperTc103 simHelper(simName, MicroSeconds(0), MicroSeconds(1000));
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }

    if (!topologyYaml.empty())
    {
        NS_ABORT_MSG_IF(nHost != 8,
                        "nHost conflicts with TopologyYaml; use a different topology YAML");
        hb::ApplyStarTopologyConfig(simHelper, hb::LoadTopologyYaml(topologyYaml));
    }
    else
    {
        simHelper.ConfigTopology(nHost,
                                 recvLinkCapacity,
                                 sendLinkCapacity,
                                 linkDelay);
        simHelper.SetDramClockPeriod(PicoSeconds(1250)); // 1.25ns 
        simHelper.SetMTU(1000);
    }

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
    } else {
        // fallback to default router BM config
    }

    // Add flow (2 incast, 2 burst incast, 1 stable)
    uint32_t recvNode = 3;
    uint32_t congestSendNode = 2;
    uint32_t burstSendNode = 2;
    uint32_t srcId = recvNode;

    for (uint32_t i = 0; i < congestSendNode; i++)
    {
        simHelper.AddFlow(srcId, 1, MicroSeconds(0), MicroSeconds(200), DataRate("100Gbps"));
        std::cout << "add flow from server " << srcId << " to server 1" << std::endl;
        srcId++;
    }

    for (uint32_t i = 0; i < burstSendNode; i++)
    {
        simHelper.AddFlow(srcId,
                          2,
                          MicroSeconds(100),
                          MicroSeconds(200),
                          DataRate("100Gbps"));
        std::cout << "add flow from server " << srcId << " to server 2" << std::endl;
        srcId++;
    }

    simHelper.AddFlow(srcId, 0, MicroSeconds(0), MicroSeconds(400), DataRate("100Gbps"));
    std::cout << "add flow from server " << srcId << " to server 0" << std::endl;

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
