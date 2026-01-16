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

    hb::StarSimHelperTc104 simHelper("star-sim-test-04", MicroSeconds(0), MicroSeconds(1000));

    simHelper.ConfigTopology(nHost,
                             recvLinkCapacity,
                             sendLinkCapacity,
                             linkDelay);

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
        "ns3::ConstantRandomVariable[Constant=0.000036]",
        "ns3::ConstantRandomVariable[Constant=0.000036]"
    );

    // burst 2
    simHelper.AddFlow(
        1,
        2,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        "ns3::ConstantRandomVariable[Constant=0.000036]",
        "ns3::ConstantRandomVariable[Constant=0.000036]"
    );

    // burst 3
    simHelper.AddFlow(
        2,
        3,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        "ns3::ConstantRandomVariable[Constant=0.000036]",
        "ns3::ConstantRandomVariable[Constant=0.000036]"
    );

    // burst 4
    simHelper.AddFlow(
        3,
        4,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        "ns3::ConstantRandomVariable[Constant=0.000036]",
        "ns3::ConstantRandomVariable[Constant=0.000036]"
    );

    // burst 5
    simHelper.AddFlow(
        4,
        5,
        MicroSeconds(0), 
        MicroSeconds(720), 
        DataRate("200Gbps"),
        0,
        "ns3::ConstantRandomVariable[Constant=0.000036]",
        "ns3::ConstantRandomVariable[Constant=0.000036]"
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

    simHelper.Run();

    return 0;
}
