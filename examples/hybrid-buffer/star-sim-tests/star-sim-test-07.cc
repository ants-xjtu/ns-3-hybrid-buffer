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
    uint32_t nHost = 3;
    DataRate recvLinkCapacity = DataRate("700Gbps");
    DataRate sendLinkCapacity = DataRate("100Gbps");
    Time linkDelay = MicroSeconds(1);
    Time measureWindow = MicroSeconds(1);

    std::string burstOnTime700G = "ns3::ConstantRandomVariable[Constant=0.000020]";
    std::string burstOffTime700G = "ns3::ConstantRandomVariable[Constant=0.000180]";

    std::string burstOnTime500G = "ns3::ConstantRandomVariable[Constant=0.000040]";
    std::string burstOffTime500G = "ns3::ConstantRandomVariable[Constant=0.000160]";

    hb::StarSimHelperTc107 simHelper("star-sim-test-07", MicroSeconds(0), MicroSeconds(1500));

    simHelper.ConfigTopology(nHost,
                             recvLinkCapacity,
                             sendLinkCapacity,
                             linkDelay);

    // simHelper.AddProtectedQueue(1, 0);
    // simHelper.AddProtectedQueue(3, 2);
    // simHelper.AddProtectedQueue(4, 2);
    // simHelper.AddProtectedQueue(1, 2);

    // Add flow (2 burst, 7 stable)
    // high priority brust flow, 500G->100G, ontime 50us, offtime 300us, flowsize 5MB (2.5MB accumulated),
    // low priority brust flow, 200G->100G, ontime 50us, offtime 300us, flowsize 1.25MB (625KB accumulated),
    // set flowsize to 0 to infinitely send packets

    // burst 1, high priority, 500G->100G
    simHelper.AddFlow(
        0,
        1,
        MicroSeconds(20),
        MicroSeconds(1000),
        DataRate("500Gbps"),
        0,
        burstOnTime500G,
        burstOffTime500G
    );

    // burst 2, low priority, 200G -> 100G
    simHelper.AddFlow(
        1,
        2,
        MicroSeconds(0), 
        MicroSeconds(1000), 
        DataRate("700Gbps"),
        0,
        burstOnTime700G,
        burstOffTime700G
    );

    // stable 7
    simHelper.AddFlow(
        2,
        0,
        MicroSeconds(0), 
        MicroSeconds(1000), 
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

    simHelper.Run();

    return 0;
}
