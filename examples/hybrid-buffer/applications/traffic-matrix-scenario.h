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

struct TrafficMatrixPortSelection
{
    TrafficMatrixScenario scenario;
    std::vector<uint32_t> originalPortToReducedPort;
};

TrafficMatrixScenario LoadTrafficMatrixScenario(const std::string& matrixFile);
void ValidateTrafficMatrixScenario(const TrafficMatrixScenario& scenario,
                                   const std::string& sourcePath);
TrafficMatrixPortSelection ReduceTrafficMatrixPorts(const TrafficMatrixScenario& scenario,
                                                     uint32_t portCount);

} // namespace hb

} // namespace ns3

#endif
