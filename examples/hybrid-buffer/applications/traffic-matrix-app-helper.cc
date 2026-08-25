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
                                  MatrixFlowStartMode flowStartMode,
                                  Time flowStartMean,
                                  double destinationEgressRateGbps)
{
    NS_ABORT_MSG_IF(matrixRateScale <= 0.0, "matrixRateScale must be positive");
    NS_ABORT_MSG_IF(senderLinkRateGbps <= 0.0, "senderLinkRateGbps must be positive");
    NS_ABORT_MSG_IF(!std::isfinite(destinationEgressRateGbps) ||
                        destinationEgressRateGbps < 0.0,
                    "destinationEgressRateGbps must be finite and non-negative");
    NS_ABORT_MSG_IF(flowStopTime <= flowStartTime, "flow stop time must be after flow start time");
    NS_ABORT_MSG_IF(scenario.epochs.empty(), "traffic matrix scenario must contain an epoch");

    const Time matrixStartTime = scenario.epochs.front().startTime;
    const Time matrixStopTime = scenario.epochs.back().stopTime;
    const Time matrixDuration = matrixStopTime - matrixStartTime;
    NS_ABORT_MSG_IF(matrixDuration <= TimeStep(0), "traffic matrix duration must be positive");

    const DataRate senderOnRate = ConvertGbpsToDataRate(senderLinkRateGbps);
    const DataRate destinationEgressRate =
        ConvertGbpsToDataRate(destinationEgressRateGbps > 0.0 ? destinationEgressRateGbps
                                                              : senderLinkRateGbps);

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

    if (flowStartMode == MatrixFlowStartMode::ZERO)
    {
        return plans;
    }

    const Time flowStartWindowStart = std::max(flowStartTime, matrixStartTime);
    const Time flowStartWindowStop = std::min(flowStopTime, matrixStopTime);
    NS_ABORT_MSG_IF(flowStartWindowStop <= flowStartWindowStart,
                    "Traffic-matrix time window must overlap the simulation window");

    if (flowStartMode == MatrixFlowStartMode::LOAD_AWARE)
    {
        NS_ABORT_MSG_IF(flowStartMean <= TimeStep(0),
                        "load-aware flow start mean must be positive");
    }
    if (plans.empty())
    {
        return plans;
    }

    double flowStartMeanSeconds = matrixDuration.GetSeconds() / static_cast<double>(plans.size());
    if (flowStartMode == MatrixFlowStartMode::LOAD_AWARE ||
        (flowStartMode != MatrixFlowStartMode::LOAD_AWARE_INCAST &&
         flowStartMean > TimeStep(0)))
    {
        flowStartMeanSeconds = flowStartMean.GetSeconds();
    }
    NS_ABORT_MSG_IF(flowStartMeanSeconds <= 0.0, "flow start mean must be positive");

    const Time flowStartWindowDuration = flowStartWindowStop - flowStartWindowStart;
    std::vector<Time> maximumStartOffsets(plans.size(), TimeStep(0));
    for (std::size_t index = 0; index < plans.size(); ++index)
    {
        auto& plan = plans[index];
        const long double flowDurationSeconds = static_cast<long double>(plan.targetWireBytes) *
                                                8.0L /
                                                static_cast<long double>(senderOnRate.GetBitRate());
        const Time flowDuration = Seconds(static_cast<double>(flowDurationSeconds));
        NS_ABORT_MSG_IF(flowDuration > flowStartWindowDuration,
                        "Traffic-matrix time window is too short for flow " << plan.srcId << "->"
                                                                            << plan.dstId);
        maximumStartOffsets[index] = flowStartWindowDuration - flowDuration;
        plan.startTime = flowStartWindowStart;
    }

    if (flowStartMode == MatrixFlowStartMode::LOAD_AWARE)
    {
        std::vector<std::vector<std::size_t>> planIndicesByDestination(scenario.numPorts);
        for (std::size_t index = 0; index < plans.size(); ++index)
        {
            planIndicesByDestination[plans[index].dstId].push_back(index);
        }

        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            auto& planIndices = planIndicesByDestination[dst];
            if (planIndices.empty())
            {
                continue;
            }

            Ptr<UniformRandomVariable> orderRv = CreateObject<UniformRandomVariable>();
            orderRv->SetStream(static_cast<int64_t>(scenario.numPorts) + static_cast<int64_t>(dst));
            for (std::size_t index = planIndices.size(); index > 1; --index)
            {
                const auto swapIndex = static_cast<std::size_t>(
                    orderRv->GetInteger(0, static_cast<uint32_t>(index - 1)));
                std::swap(planIndices[index - 1], planIndices[swapIndex]);
            }

            const double gapMeanSeconds =
                flowStartMeanSeconds / static_cast<double>(planIndices.size());
            NS_ABORT_MSG_IF(gapMeanSeconds <= 0.0,
                            "load-aware destination flow start gap mean must be positive");

            Ptr<ExponentialRandomVariable> startTimeRv = CreateObject<ExponentialRandomVariable>();
            startTimeRv->SetAttribute("Mean", DoubleValue(gapMeanSeconds));
            startTimeRv->SetStream(static_cast<int64_t>(dst));

            std::vector<Time> suffixMinimumOffsets(planIndices.size(), TimeStep(0));
            for (std::size_t reverse = planIndices.size(); reverse-- > 0;)
            {
                const Time maximumStartOffset = maximumStartOffsets[planIndices[reverse]];
                suffixMinimumOffsets[reverse] =
                    reverse + 1 < planIndices.size()
                        ? std::min(maximumStartOffset, suffixMinimumOffsets[reverse + 1])
                        : maximumStartOffset;
            }

            Time cumulativeOffset = TimeStep(0);
            for (std::size_t index = 0; index < planIndices.size(); ++index)
            {
                const Time maximumCumulativeOffset = suffixMinimumOffsets[index];
                const Time remainingOffset = maximumCumulativeOffset - cumulativeOffset;
                NS_ABORT_MSG_IF(remainingOffset < TimeStep(0),
                                "load-aware flow starts exhausted the destination time window");
                if (remainingOffset > TimeStep(0))
                {
                    startTimeRv->SetAttribute("Bound", DoubleValue(remainingOffset.GetSeconds()));
                    cumulativeOffset += Seconds(startTimeRv->GetValue());
                    NS_ABORT_MSG_IF(cumulativeOffset > maximumCumulativeOffset,
                                    "load-aware flow start exceeded the destination suffix bound");
                }
                plans[planIndices[index]].startTime = flowStartWindowStart + cumulativeOffset;
            }
        }
        return plans;
    }

    if (flowStartMode == MatrixFlowStartMode::LOAD_AWARE_INCAST)
    {
        std::vector<std::vector<std::size_t>> planIndicesByDestination(scenario.numPorts);
        for (std::size_t index = 0; index < plans.size(); ++index)
        {
            planIndicesByDestination[plans[index].dstId].push_back(index);
        }

        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            const auto& planIndices = planIndicesByDestination[dst];
            if (planIndices.empty())
            {
                continue;
            }

            long double batchBits = 0.0L;
            Time maximumSingleFlowDuration = TimeStep(0);
            for (const std::size_t planIndex : planIndices)
            {
                batchBits += static_cast<long double>(plans[planIndex].targetWireBytes) * 8.0L;
                const long double flowDurationSeconds =
                    static_cast<long double>(plans[planIndex].targetWireBytes) * 8.0L /
                    static_cast<long double>(senderOnRate.GetBitRate());
                maximumSingleFlowDuration =
                    std::max(maximumSingleFlowDuration,
                             Seconds(static_cast<double>(flowDurationSeconds)));
            }

            const Time batchDuration = Seconds(static_cast<double>(
                batchBits / static_cast<long double>(destinationEgressRate.GetBitRate())));
            const Time reservedDuration = std::max(maximumSingleFlowDuration, batchDuration);
            NS_ABORT_MSG_IF(reservedDuration > flowStartWindowDuration,
                            "Load-aware incast batch cannot finish within the matrix traffic "
                            "window for dst "
                                << dst);
            const Time safeWindow = flowStartWindowDuration - reservedDuration;

            Time startOffset = TimeStep(0);
            if (safeWindow > TimeStep(0))
            {
                Ptr<ExponentialRandomVariable> startTimeRv =
                    CreateObject<ExponentialRandomVariable>();
                constexpr double kIncastCompletionProbability = 0.95;
                const double incastMeanSeconds =
                    safeWindow.GetSeconds() /
                    (-std::log1p(-kIncastCompletionProbability));
                NS_ABORT_MSG_IF(!std::isfinite(incastMeanSeconds) ||
                                    incastMeanSeconds <= 0.0,
                                "Load-aware incast flow start mean must be finite and positive");
                startTimeRv->SetAttribute("Mean", DoubleValue(incastMeanSeconds));
                startTimeRv->SetAttribute("Bound", DoubleValue(safeWindow.GetSeconds()));
                startTimeRv->SetStream(static_cast<int64_t>(dst));
                startOffset = Seconds(startTimeRv->GetValue());
            }

            for (const std::size_t planIndex : planIndices)
            {
                plans[planIndex].startTime = flowStartWindowStart + startOffset;
            }
        }
        return plans;
    }

    std::vector<std::vector<std::size_t>> planIndicesByDestination(scenario.numPorts);
    for (std::size_t index = 0; index < plans.size(); ++index)
    {
        planIndicesByDestination[plans[index].dstId].push_back(index);
    }

    for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
    {
        const auto& planIndices = planIndicesByDestination[dst];
        if (planIndices.empty())
        {
            continue;
        }

        Time maximumStartOffset = maximumStartOffsets[planIndices.front()];
        for (const std::size_t planIndex : planIndices)
        {
            maximumStartOffset = std::min(maximumStartOffset, maximumStartOffsets[planIndex]);
        }

        Time startOffset = TimeStep(0);
        if (maximumStartOffset > TimeStep(0))
        {
            Ptr<ExponentialRandomVariable> startTimeRv = CreateObject<ExponentialRandomVariable>();
            startTimeRv->SetAttribute("Mean", DoubleValue(flowStartMeanSeconds));
            startTimeRv->SetAttribute("Bound", DoubleValue(maximumStartOffset.GetSeconds()));
            startTimeRv->SetStream(static_cast<int64_t>(dst));
            startOffset = Seconds(startTimeRv->GetValue());
        }

        for (const std::size_t planIndex : planIndices)
        {
            plans[planIndex].startTime = flowStartWindowStart + startOffset;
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
    return BuildRandomizedUdpMatrixFlowPlans(scenario,
                                             pktSize,
                                             matrixRateScale,
                                             senderLinkRateGbps,
                                             flowStartTime,
                                             flowStopTime,
                                             randomizeStartTimes ? MatrixFlowStartMode::RANDOM
                                                                 : MatrixFlowStartMode::ZERO,
                                             flowStartMean);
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
