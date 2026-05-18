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

double
HurstToParetoShape(double hurst)
{
    return 3.0 - 2.0 * hurst;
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

std::vector<MatrixRandomizedUdpFlowPlan>
BuildRandomizedUdpMatrixFlowPlans(const TrafficMatrixScenario& scenario,
                                  uint32_t pktSize,
                                  double matrixRateScale,
                                  double senderLinkRateGbps,
                                  Time meanOnTime,
                                  double paretoHurst)
{
    NS_ABORT_MSG_IF(matrixRateScale <= 0.0, "matrixRateScale must be positive");
    NS_ABORT_MSG_IF(senderLinkRateGbps <= 0.0, "senderLinkRateGbps must be positive");
    NS_ABORT_MSG_IF(meanOnTime <= TimeStep(0), "meanOnTime must be positive");

    const double paretoShape = HurstToParetoShape(paretoHurst);
    NS_ABORT_MSG_IF(paretoShape <= 1.0,
                    "paretoHurst must map to a Pareto shape greater than 1 for finite mean");

    const double meanOnTimeSeconds = meanOnTime.GetSeconds();
    const double paretoScaleSeconds = meanOnTimeSeconds * (paretoShape - 1.0) / paretoShape;
    const DataRate senderOnRate = ConvertGbpsToDataRate(senderLinkRateGbps);

    std::vector<MatrixRandomizedUdpFlowPlan> plans;
    plans.reserve(scenario.numPorts * scenario.numPorts);

    for (uint32_t src = 0; src < scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            if (src == dst)
            {
                continue;
            }

            MatrixRandomizedUdpFlowPlan plan{};
            plan.srcId = src;
            plan.dstId = dst;
            plan.pktSize = pktSize;

            for (const auto& epoch : scenario.epochs)
            {
                const double scaledRateGbps = epoch.rateGbps[src][dst] * matrixRateScale;
                if (scaledRateGbps <= 0.0)
                {
                    continue;
                }

                NS_ABORT_MSG_IF(scaledRateGbps > senderLinkRateGbps + 1e-9,
                                "Scaled matrix entry " << scaledRateGbps
                                                       << "Gbps exceeds sender link rate "
                                                       << senderLinkRateGbps << "Gbps for flow "
                                                       << src << "->" << dst);

                const double dutyCycle = scaledRateGbps / senderLinkRateGbps;
                const double meanOffTimeSeconds =
                    meanOnTimeSeconds * (1.0 - dutyCycle) / dutyCycle;

                plan.intervals.push_back({epoch.startTime,
                                          epoch.stopTime,
                                          senderOnRate,
                                          meanOnTimeSeconds,
                                          meanOffTimeSeconds,
                                          paretoScaleSeconds,
                                          paretoShape});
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
