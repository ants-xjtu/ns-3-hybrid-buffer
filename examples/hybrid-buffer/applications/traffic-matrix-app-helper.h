#ifndef TRAFFIC_MATRIX_APP_HELPER_H
#define TRAFFIC_MATRIX_APP_HELPER_H

#include "../helper/star-sim-helper.h"
#include "traffic-matrix-scenario.h"

namespace ns3
{

namespace hb
{

struct MatrixUdpRateInterval
{
    Time startTime;
    Time stopTime;
    DataRate rate;
};

struct MatrixUdpFlowPlan
{
    uint32_t srcId;
    uint32_t dstId;
    uint32_t pktSize;
    std::vector<MatrixUdpRateInterval> intervals;
};

struct MatrixRandomizedUdpFlowPlan
{
    uint32_t srcId;
    uint32_t dstId;
    uint32_t pktSize;
    Time startTime;
    Time stopTime;
    DataRate onRate;
    double targetMeanRateGbps;
    uint64_t targetWireBytes;
};

enum class MatrixFlowStartMode
{
    RANDOM,
    ZERO,
    LOAD_AWARE,
    LOAD_AWARE_INCAST,
};

std::vector<MatrixUdpFlowPlan> BuildUdpMatrixFlowPlans(const TrafficMatrixScenario& scenario,
                                                       uint32_t pktSize);

std::vector<MatrixRandomizedUdpFlowPlan> BuildRandomizedUdpMatrixFlowPlans(
    const TrafficMatrixScenario& scenario,
    uint32_t pktSize,
    double matrixRateScale,
    double senderLinkRateGbps,
    Time flowStartTime,
    Time flowStopTime,
    MatrixFlowStartMode flowStartMode,
    Time flowStartMean,
    double destinationEgressRateGbps = 0.0);

std::vector<MatrixRandomizedUdpFlowPlan> BuildRandomizedUdpMatrixFlowPlans(
    const TrafficMatrixScenario& scenario,
    uint32_t pktSize,
    double matrixRateScale,
    double senderLinkRateGbps,
    Time flowStartTime,
    Time flowStopTime,
    bool randomizeStartTimes,
    Time flowStartMean);

void InstallUdpMatrixTraffic(StarSimHelper& sim,
                             const TrafficMatrixScenario& scenario,
                             uint32_t pktSize);

} // namespace hb

} // namespace ns3

#endif
