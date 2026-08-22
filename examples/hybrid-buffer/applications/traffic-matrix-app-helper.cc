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
                                  Time flowStopTime,
                                  bool randomizeStartTimes,
                                  Time flowStartMean)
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
                                "Scaled matrix entry "
                                    << scaledRateGbps << "Gbps exceeds sender link rate "
                                    << senderLinkRateGbps << "Gbps for flow " << src << "->"
                                    << dst);
                targetBits +=
                    static_cast<long double>(scaledRateGbps) * 1e9L *
                    static_cast<long double>((epoch.stopTime - epoch.startTime).GetSeconds());
            }

            if (targetBits <= 0.0L)
            {
                continue;
            }

            const double targetMeanRateGbps =
                static_cast<double>(targetBits / matrixDuration.GetSeconds() / 1e9L);
            const uint64_t targetWireBytes = static_cast<uint64_t>(std::llround(targetBits / 8.0L));

            plans.push_back({src,
                             dst,
                             pktSize,
                             flowStartTime,
                             flowStopTime,
                             senderOnRate,
                             targetMeanRateGbps,
                             targetWireBytes});
        }
    }

    if (!randomizeStartTimes)
    {
        return plans;
    }

    const Time flowStartWindowStart = std::max(flowStartTime, matrixStartTime);
    const Time flowStartWindowStop = std::min(flowStopTime, matrixStopTime);
    NS_ABORT_MSG_IF(flowStartWindowStop <= flowStartWindowStart,
                    "Traffic-matrix time window must overlap the simulation window");

    if (plans.empty())
    {
        return plans;
    }

    const double flowStartMeanSeconds =
        flowStartMean > TimeStep(0)
            ? flowStartMean.GetSeconds()
            : matrixDuration.GetSeconds() / static_cast<double>(plans.size());
    NS_ABORT_MSG_IF(flowStartMeanSeconds <= 0.0, "flow start mean must be positive");

    for (auto& plan : plans)
    {
        const long double flowDurationSeconds = static_cast<long double>(plan.targetWireBytes) *
                                                8.0L /
                                                static_cast<long double>(senderOnRate.GetBitRate());
        const Time flowDuration = Seconds(static_cast<double>(flowDurationSeconds));
        NS_ABORT_MSG_IF(flowDuration > flowStartWindowStop - flowStartWindowStart,
                        "Traffic-matrix time window is too short for flow " << plan.srcId << "->"
                                                                            << plan.dstId);
        const Time latestStartTime = flowStartWindowStop - flowDuration;
        const Time maximumStartOffset = latestStartTime - flowStartWindowStart;
        plan.startTime = flowStartWindowStart;
        if (maximumStartOffset > TimeStep(0))
        {
            Ptr<ExponentialRandomVariable> startTimeRv = CreateObject<ExponentialRandomVariable>();
            startTimeRv->SetAttribute("Mean", DoubleValue(flowStartMeanSeconds));
            startTimeRv->SetAttribute("Bound", DoubleValue(maximumStartOffset.GetSeconds()));
            startTimeRv->SetStream(static_cast<int64_t>(plan.srcId) * scenario.numPorts +
                                   plan.dstId);
            plan.startTime += Seconds(startTimeRv->GetValue());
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
