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
                                        2);
        }
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    uint32_t nHost = 8;
    DataRate recvLinkCapacity = DataRate("200Gbps");
    DataRate sendLinkCapacity = DataRate("100Gbps");
    Time linkDelay = MicroSeconds(1);
    Time measureWindow = MicroSeconds(1);

    std::string burstOnTime200G = "ns3::ConstantRandomVariable[Constant=0.000040]";
    std::string burstOffTime200G = "ns3::ConstantRandomVariable[Constant=0.000040]";

    hb::StarSimHelperTc104 simHelper("star-sim-test-04", MicroSeconds(0), MicroSeconds(1000));

    simHelper.ConfigTopology(nHost,
                             recvLinkCapacity,
                             sendLinkCapacity,
                             linkDelay);

    // simHelper.AddProtectedQueue(1, 2);
    // simHelper.AddProtectedQueue(2, 2);
    // simHelper.AddProtectedQueue(3, 2);

    simHelper.SetQueueType(VirtualOutputQueueManager::QueueType::UNIFIED);
    simHelper.SetAdmissionPolicy(TrafficManager::AdmissionPolicy::BANDWIDTH_AWARE);
    simHelper.SetEvictionPolicy(TrafficManager::EvictionPolicy::BANDWIDTH_AWARE);
    simHelper.SetWriteBufferNum(1L << 8); // 256 cells, 128KB

    // Add flow (5 burst, 3 stable)
    // brust flow, 200G->100G, ontime 36us, offtime 144us, flowsize 900KB (450KB accumulated), 
    // set flowsize to 0 to infinitely send packets

    // burst 1
    simHelper.AddFlow(
        0,
        1,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        burstOnTime200G,
        burstOffTime200G
    );

    // burst 2
    simHelper.AddFlow(
        1,
        2,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        burstOnTime200G,
        burstOffTime200G
    );

    // burst 3
    simHelper.AddFlow(
        2,
        3,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        burstOnTime200G,
        burstOffTime200G
    );

    // burst 4
    simHelper.AddFlow(
        3,
        4,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        burstOnTime200G,
        burstOffTime200G
    );

    // burst 5
    simHelper.AddFlow(
        4,
        5,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        burstOnTime200G,
        burstOffTime200G
    );

    // stable 1
    simHelper.AddFlow(
        5,
        6,
        MicroSeconds(0), 
        MicroSeconds(900), 
        DataRate("100Gbps")
    );

    // stable 2
    simHelper.AddFlow(
        6,
        7,
        MicroSeconds(0), 
        MicroSeconds(900), 
        DataRate("100Gbps")
    );

    // stable 3
    simHelper.AddFlow(
        7,
        0,
        MicroSeconds(0), 
        MicroSeconds(900), 
        DataRate("100Gbps")
    );

    // buffer usage
    simHelper.EnableSramBufferUsageTracing();
    simHelper.EnableDramBufferUsageTracing();
    simHelper.EnableWriteBufferUsageTracing();

    // queue status
    simHelper.EnableVOQUsageTracing();
    simHelper.EnableGlobalStatsTracing();

    // throughput
    simHelper.EnablePortThroughputTracing(measureWindow);
    simHelper.EnableSramThroughputTracing(measureWindow);
    simHelper.EnableWBufferThroughputTracing(measureWindow);
    simHelper.EnableHbmThroughputTracing(measureWindow);

    simHelper.EnablePacketArrivalTracing();
    simHelper.EnablePacketReadLatencyTracing();
    simHelper.EnableDramSchedulerTracing();

    simHelper.Run();

    return 0;
}
