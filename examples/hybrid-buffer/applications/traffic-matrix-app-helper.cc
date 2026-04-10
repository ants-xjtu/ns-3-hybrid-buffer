#include "traffic-matrix-app-helper.h"

#include <cmath>

namespace ns3
{

namespace hb
{

namespace
{

DataRate
ConvertGbpsToDataRate(double rateGbps)
{
    const auto rateBps = static_cast<uint64_t>(std::llround(rateGbps * 1e9));
    return DataRate(rateBps);
}

} // namespace

std::vector<MatrixUdpFlowPlan>
BuildUdpMatrixFlowPlans(const TrafficMatrixScenario& scenario, uint32_t pktSize)
{
    std::vector<MatrixUdpFlowPlan> plans;
    plans.reserve(scenario.numPorts * scenario.numPorts);

    for (uint32_t src = 0; src < scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            if (src == dst)
            {
                continue;
            }

            MatrixUdpFlowPlan plan{};
            plan.srcId = src;
            plan.dstId = dst;
            plan.pktSize = pktSize;

            for (const auto& epoch : scenario.epochs)
            {
                const double rateGbps = epoch.rateGbps[src][dst];
                if (rateGbps <= 0.0)
                {
                    continue;
                }
                plan.intervals.push_back(
                    {epoch.startTime, epoch.stopTime, ConvertGbpsToDataRate(rateGbps)});
            }

            if (!plan.intervals.empty())
            {
                plans.push_back(plan);
            }
        }
    }
    return plans;
}

void
InstallUdpMatrixTraffic(StarSimHelper& sim,
                        const TrafficMatrixScenario& scenario,
                        uint32_t pktSize)
{
    for (const auto& plan : BuildUdpMatrixFlowPlans(scenario, pktSize))
    {
        for (const auto& interval : plan.intervals)
        {
            sim.AddFlow(plan.srcId,
                        plan.dstId,
                        interval.startTime,
                        interval.stopTime,
                        interval.rate,
                        0,
                        "ns3::ConstantRandomVariable[Constant=1000]",
                        "ns3::ConstantRandomVariable[Constant=0]",
                        plan.pktSize);
        }
    }
}

} // namespace hb

} // namespace ns3
