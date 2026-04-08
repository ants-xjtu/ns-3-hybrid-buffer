#ifndef TRAFFIC_MATRIX_SCENARIO_H
#define TRAFFIC_MATRIX_SCENARIO_H

#include "ns3/core-module.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

namespace hb
{

struct TrafficMatrixEpoch
{
    uint32_t epochIndex;
    Time startTime;
    Time stopTime;
    std::vector<std::vector<double>> rateGbps;
};

struct TrafficMatrixScenario
{
    uint32_t numPorts;
    double portRateGbps;
    uint32_t numEpochs;
    Time epochDuration;
    std::string mode;
    std::vector<TrafficMatrixEpoch> epochs;
};

TrafficMatrixScenario LoadTrafficMatrixScenario(const std::string& matrixFile);
void ValidateTrafficMatrixScenario(const TrafficMatrixScenario& scenario,
                                   const std::string& sourcePath);

} // namespace hb

} // namespace ns3

#endif
