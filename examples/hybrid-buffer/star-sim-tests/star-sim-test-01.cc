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
#include "ns3/log.h"

using namespace ns3;

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc101 : public StarSimHelper
{
  public:
    StarSimHelperTc101(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc101() override;
};

StarSimHelperTc101::StarSimHelperTc101(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc101::~StarSimHelperTc101()
{
    NS_LOG_FUNCTION(this);
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    uint32_t nHost = 3;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    DataRate sendLinkCapacity = DataRate("100Gbps");
    Time linkDelay = MicroSeconds(1);

    hb::StarSimHelperTc101 simHelper("star-sim-test-01", MilliSeconds(0), MilliSeconds(3));

    simHelper.ConfigTopology(nHost,
                             recvLinkCapacity,
                             sendLinkCapacity,
                             linkDelay);

    simHelper.SetQueueType(VirtualOutputQueueManager::QueueType::UNIFIED);
    simHelper.SetBMPolicy(TrafficManager::BMPolicy::BANDWIDTH_AWARE);
    simHelper.SetWriteBufferNum(1L << 8); // 256 cells, 128KB

    // stable flow
    simHelper.AddFlow(0, 1, MilliSeconds(0), MilliSeconds(1), DataRate("100Gbps"));
    simHelper.AddFlow(1, 2, MilliSeconds(0), MilliSeconds(1), DataRate("100Gbps"));
    simHelper.AddFlow(2, 0, MilliSeconds(0), MilliSeconds(1), DataRate("100Gbps"));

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

    simHelper.Run();

    return 0;
}
