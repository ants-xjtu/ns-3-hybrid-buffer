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

std::vector<MatrixUdpFlowPlan> BuildUdpMatrixFlowPlans(const TrafficMatrixScenario& scenario,
                                                       uint32_t pktSize);

void InstallUdpMatrixTraffic(StarSimHelper& sim,
                             const TrafficMatrixScenario& scenario,
                             uint32_t pktSize);

} // namespace hb

} // namespace ns3

#endif
