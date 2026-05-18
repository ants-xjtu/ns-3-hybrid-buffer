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
 *          s0    s1
 *                           core link(40Gbps)
 *
 *    l0    l1    l2    l3
 *     |     |     |     |   edge link(10Gpbs)
 *    s0    s0    s0    s0
 *    s1    s1    s1    s1  
 *    s2    s2    s2    s2
 *    s3    s3    s3    s3
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: 120Gbps burst UDP flows to n2, HP queue
 */
#include "../helper/leaf-spine-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <string>
#include <strings.h>

using namespace ns3;

namespace
{

void
ConfigureBufferModel(ns3::hb::LeafSpineSimHelper& simHelper, const std::string& bm)
{
    TrafficManagerConfig leafConfig = simHelper.GetLeafConfig();
    TrafficManagerConfig spineConfig = simHelper.GetSpineConfig();

    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
    }
    else
    {
        NS_FATAL_ERROR("Unsupported bm '" << bm
                                          << "'. Use dt-evict, bbm, occamy, pushout, or dt-spill.");
    }

    leafConfig.sramBufferNum = 64 << 10;
    spineConfig.sramBufferNum = 64 << 10;

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
}

} // namespace

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class LeafSpineSimHelperTc101 : public LeafSpineSimHelper
{
  public:
    LeafSpineSimHelperTc101(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~LeafSpineSimHelperTc101() override;

    //void SetupRouterPacketFilter() override;
};

LeafSpineSimHelperTc101::LeafSpineSimHelperTc101(std::string simName, Time start, Time stop)
    : LeafSpineSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

LeafSpineSimHelperTc101::~LeafSpineSimHelperTc101()
{
    NS_LOG_FUNCTION(this);
}

/*
void
StarSimCDFHelperTc101::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule: All flows goto hp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
        {
            rootFilter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                        m_spokeInterfaces.GetAddress(sid),
                                        m_spokeInterfaces.GetAddress(0),
                                        Ipv4Mask::GetOnes(),
                                        Ipv4Mask::GetOnes(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (hp)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
            {
                l2Filter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                          m_spokeInterfaces.GetAddress(sid),
                                          m_spokeInterfaces.GetAddress(0),
                                          Ipv4Mask::GetOnes(),
                                          Ipv4Mask::GetOnes(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          0);
            }
            l2Qdisc->AddPacketFilter(l2Filter);
        }
    }
}
*/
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
    std::string rdmaFlowFile = "examples/hybrid-buffer/leaf-spine-basic-tests/hybrid-buffer-test-leaf-spine-tc1-01-rdma.csv";
    std::string simName = "test-tc1-01";
    std::string bm = "dt-evict";
    std::string outputDir;
    double load = 0.9;
    uint64_t trafficDuration = 50;
    bool enableTracing = true;
    bool selfTest = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for trace and flow-monitor files.", simName);
    cmd.AddValue("CDFFilePath", "CDFFilePath.", csvFile);
    cmd.AddValue("RdmaFlowFile", "Path to RDMA flow CSV.", rdmaFlowFile);
    cmd.AddValue("bm", "Buffer model: dt-evict, bbm, occamy, pushout, dt-spill.", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("CDFload", "CDFload.", load);
    cmd.AddValue("TrafficDuration", "trafficDuration.", trafficDuration);
    cmd.AddValue("EnableTracing", "Enable high-volume helper tracing.", enableTracing);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        return 0;
    }

    uint32_t numSpines = 2;
    uint32_t numLeaves = 4;
    uint32_t numServersPerLeaf = 4;
    DataRate coreLinkCapacity = DataRate("40Gbps");
    Time coreLinkDelay = MicroSeconds(10);
    DataRate edgeLinkCapacity = DataRate("10Gbps");
    Time edgeLinkDelay = MicroSeconds(100);

    hb::LeafSpineSimHelperTc101 simHelper(simName, MilliSeconds(0), MilliSeconds(20));
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }

    simHelper.ConfigTopology(numSpines,
                             numLeaves,
                             numServersPerLeaf,
                             coreLinkCapacity,
                             edgeLinkCapacity,
                             coreLinkDelay,
                             edgeLinkDelay);

    std::cout << "The traffic cdf file is " << csvFile 
              << " the load is " << load 
              << " and the trafficduration is Millisecond " << trafficDuration 
              << std::endl;

    ConfigureBufferModel(simHelper, bm);

    if (!rdmaFlowFile.empty())
    {
        std::cout << "Using RDMA flow file " << rdmaFlowFile << std::endl;
        simHelper.ConfigRdmaTraffic(rdmaFlowFile);
    }
    
    // use the fundamental traffic set.
    // simHelper.ConfigTraffic(load, csvFile, MilliSeconds(trafficDuration));

    if (enableTracing)
    {
        // buffer usage
        simHelper.EnableSramBufferUsageTracing();
        simHelper.EnableDramBufferUsageTracing();
        simHelper.EnableWriteBufferUsageTracing();

        // queue status
        simHelper.EnableVOQUsageTracing();
        simHelper.EnableGlobalStatsTracing();

        // throughput
        simHelper.EnablePortThroughputTracing();
        simHelper.EnableSramThroughputTracing();
        simHelper.EnableWBufferThroughputTracing();
        simHelper.EnableHbmThroughputTracing();
    }

    simHelper.Run();

    return 0;
}
