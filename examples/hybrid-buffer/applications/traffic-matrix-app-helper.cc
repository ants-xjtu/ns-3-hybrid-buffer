#include "traffic-matrix-app-helper.h"

#include <algorithm>
#include <cmath>

#include "ns3/double.h"
#include "ns3/random-variable-stream.h"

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

std::vector<MatrixRandomizedUdpFlowPlan>
BuildRandomizedUdpMatrixFlowPlans(const TrafficMatrixScenario& scenario,
                                  uint32_t pktSize,
                                  double matrixRateScale,
                                  double senderLinkRateGbps,
                                  Time flowStartTime,
                                  Time flowStopTime)
{
    NS_ABORT_MSG_IF(matrixRateScale <= 0.0, "matrixRateScale must be positive");
    NS_ABORT_MSG_IF(senderLinkRateGbps <= 0.0, "senderLinkRateGbps must be positive");
    NS_ABORT_MSG_IF(flowStopTime <= flowStartTime, "flow stop time must be after flow start time");
    NS_ABORT_MSG_IF(scenario.epochs.empty(), "traffic matrix scenario must contain an epoch");

    const Time matrixStartTime = scenario.epochs.front().startTime;
    const Time matrixStopTime = scenario.epochs.back().stopTime;
    const Time matrixDuration = matrixStopTime - matrixStartTime;
    NS_ABORT_MSG_IF(matrixDuration <= TimeStep(0), "traffic matrix duration must be positive");

    const DataRate senderOnRate = ConvertGbpsToDataRate(senderLinkRateGbps);

    std::vector<MatrixRandomizedUdpFlowPlan> plans;
    std::vector<uint64_t> longestWireBytesByDestination(scenario.numPorts, 0);
    std::vector<long double> targetBitsByDestination(scenario.numPorts, 0.0L);
    plans.reserve(scenario.numPorts * scenario.numPorts);

    for (uint32_t src = 0; src < scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            if (src == dst)
            {
                continue;
            }

            long double targetBits = 0.0L;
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
                targetBits += static_cast<long double>(scaledRateGbps) * 1e9L *
                              static_cast<long double>((epoch.stopTime - epoch.startTime).GetSeconds());
            }

            if (targetBits <= 0.0L)
            {
                continue;
            }

            const double targetMeanRateGbps =
                static_cast<double>(targetBits / matrixDuration.GetSeconds() / 1e9L);
            const uint64_t targetWireBytes =
                static_cast<uint64_t>(std::llround(targetBits / 8.0L));

            plans.push_back({src,
                             dst,
                             pktSize,
                             flowStartTime,
                             flowStopTime,
                             senderOnRate,
                             targetMeanRateGbps,
                             targetWireBytes});
            longestWireBytesByDestination[dst] =
                std::max(longestWireBytesByDestination[dst], targetWireBytes);
            targetBitsByDestination[dst] += targetBits;
        }
    }

    const Time destinationStartWindowStart = std::max(flowStartTime, matrixStartTime);
    const Time destinationStartWindowStop = std::min(flowStopTime, matrixStopTime);
    NS_ABORT_MSG_IF(destinationStartWindowStop <= destinationStartWindowStart,
                    "Traffic-matrix time window must overlap the simulation window");

    long double totalDestinationBits = 0.0L;
    uint32_t activeDestinationCount = 0;
    for (long double targetBits : targetBitsByDestination)
    {
        if (targetBits > 0.0L)
        {
            totalDestinationBits += targetBits;
            ++activeDestinationCount;
        }
    }
    if (activeDestinationCount == 0)
    {
        return plans;
    }

    // Match StarSimCDFSymmetricHelper: mean inter-arrival time is the average
    // arrival size divided by the aggregate offered bit rate.
    const long double averageDestinationBits = totalDestinationBits / activeDestinationCount;
    const long double aggregateTargetBitRate =
        totalDestinationBits / matrixDuration.GetSeconds();
    const double destinationStartMeanSeconds =
        static_cast<double>(averageDestinationBits / aggregateTargetBitRate);

    for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
    {
        if (longestWireBytesByDestination[dst] == 0)
        {
            continue;
        }

        const Time longestFlowDuration =
            Seconds(static_cast<double>(longestWireBytesByDestination[dst] * 8) /
                    static_cast<double>(senderOnRate.GetBitRate()));
        NS_ABORT_MSG_IF(longestFlowDuration >
                            destinationStartWindowStop - destinationStartWindowStart,
                        "Traffic-matrix time window is too short for destination " << dst
                                                                                     << "'s longest flow");
        const Time latestStartTime = destinationStartWindowStop - longestFlowDuration;
        const Time maximumStartOffset = latestStartTime - destinationStartWindowStart;
        Time destinationStartTime = destinationStartWindowStart;
        if (maximumStartOffset > TimeStep(0))
        {
            Ptr<ExponentialRandomVariable> startTimeRv = CreateObject<ExponentialRandomVariable>();
            startTimeRv->SetAttribute("Mean", DoubleValue(destinationStartMeanSeconds));
            startTimeRv->SetAttribute("Bound", DoubleValue(maximumStartOffset.GetSeconds()));
            startTimeRv->SetStream(dst);
            destinationStartTime += Seconds(startTimeRv->GetValue());
        }

        for (auto& plan : plans)
        {
            if (plan.dstId == dst)
            {
                plan.startTime = destinationStartTime;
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
