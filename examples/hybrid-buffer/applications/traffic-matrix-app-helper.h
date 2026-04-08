#ifndef TRAFFIC_MATRIX_APP_HELPER_H
#define TRAFFIC_MATRIX_APP_HELPER_H

#include "../helper/star-sim-helper.h"
#include "traffic-matrix-scenario.h"

namespace ns3
{

namespace hb
{

void InstallUdpMatrixTraffic(StarSimHelper& sim,
                             const TrafficMatrixScenario& scenario,
                             uint32_t pktSize);

} // namespace hb

} // namespace ns3

#endif
