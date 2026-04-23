/*
 * Copyright (c) 2026
 */

#ifndef STAR_SIM_TEST_03_MATRIX_COMMON_H
#define STAR_SIM_TEST_03_MATRIX_COMMON_H

#include "../applications/traffic-matrix-scenario.h"
#include "../helper/matrix-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace ns3::hb::matrixtest
{

inline std::string
RateToString(double rateGbps)
{
    std::ostringstream stream;
    stream << rateGbps << "Gbps";
    return stream.str();
}

inline uint32_t
ExpectedPortsForMatrixKind(const std::string& matrixKind)
{
    if (matrixKind == "auto")
    {
        return 0;
    }
    if (matrixKind == "geant22")
    {
        return 22;
    }
    if (matrixKind == "germany50" || matrixKind == "germany50-dfn")
    {
        return 50;
    }

    NS_FATAL_ERROR("Unknown MatrixKind '" << matrixKind
                                         << "'. Use auto, geant22, germany50, or germany50-dfn.");
    return 0;
}

inline void
ConfigBufferManagement(ns3::hb::MatrixStarSimHelper& simHelper,
                       const std::string& bm,
                       uint32_t sramBufferNum)
{
    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::OCCAMY);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::PUSHOUT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::DT);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
    else if (strcasecmp(bm.c_str(), "themis") == 0)
    {
        simHelper.SetBufferModel(TrafficManagerConfig::BufferModel::DRAM_DIRECT);
        simHelper.SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy::THEMIS);
        simHelper.SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        simHelper.SetSramBufferNum(sramBufferNum);
    }
}

inline int
RunStarSimMatrixScenario(int argc, char* argv[], const char* simName, uint32_t sramBufferNum)
{
    Time::SetResolution(Time::PS);

    std::string matrixFile;
    std::string matrixKind = "auto";
    std::string bm = "DT";
    uint32_t linkDelayUs = 1;
    uint32_t pktSize = 1000;
    uint32_t measureWindowUs = 1;
    uint32_t tracePortCount = 3;
    uint32_t meanOnTimeUs = 50;
    uint32_t hostQueueMb = 64;
    bool enableTracing = true;
    double matrixRateScale = 1.0;
    double paretoHurst = 0.8;

    CommandLine cmd(simName);
    cmd.AddValue("MatrixFile", "Path to the converted traffic matrix text file.", matrixFile);
    cmd.AddValue("MatrixKind", "auto, geant22, germany50, or germany50-dfn.", matrixKind);
    cmd.AddValue("bm", "Type of buffer management scheme.", bm);
    cmd.AddValue("LinkDelayUs", "One-way link delay in microseconds.", linkDelayUs);
    cmd.AddValue("PktSize", "MTU / packet size in bytes used for UDP sends.", pktSize);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("TracePortCount", "Number of initial switch ports to trace.", tracePortCount);
    cmd.AddValue("MatrixRateScale",
                 "Multiplier applied to each traffic-matrix entry before building OnOff traffic.",
                 matrixRateScale);
    cmd.AddValue("MeanOnTimeUs", "Mean OnTime in microseconds for Pareto On periods.", meanOnTimeUs);
    cmd.AddValue("ParetoHurst",
                 "Target Hurst parameter used to derive the Pareto shape for OnTime.",
                 paretoHurst);
    cmd.AddValue("HostQueueMb",
                 "Per-host sender queue size in MiB to absorb source-side oversubscription.",
                 hostQueueMb);
    cmd.AddValue("EnableTracing", "Enable the normal star-sim tracing path.", enableTracing);
    cmd.Parse(argc, argv);

    NS_ABORT_MSG_IF(matrixFile.empty(), "MatrixFile is required");

    const auto scenario = ns3::hb::LoadTrafficMatrixScenario(matrixFile);
    const uint32_t expectedPorts = ExpectedPortsForMatrixKind(matrixKind);
    NS_ABORT_MSG_IF(expectedPorts != 0 && scenario.numPorts != expectedPorts,
                    "MatrixKind " << matrixKind << " expects " << expectedPorts
                                   << " ports, but MatrixFile has " << scenario.numPorts);
    NS_ABORT_MSG_IF(scenario.epochs.empty(), "MatrixFile has no epochs");

    const Time simStart = Seconds(0);
    const Time simStop = scenario.epochs.back().stopTime + scenario.epochDuration;
    ns3::hb::MatrixStarSimHelper simHelper(simName, simStart, simStop);

    simHelper.ConfigTopology(scenario.numPorts,
                             DataRate(RateToString(scenario.portRateGbps)),
                             DataRate(RateToString(scenario.portRateGbps)),
                             MicroSeconds(linkDelayUs));
    simHelper.SetMTU(pktSize);
    simHelper.SetPktSize(pktSize);
    simHelper.SetMatrixRateScale(matrixRateScale);
    simHelper.SetMeanOnTime(MicroSeconds(meanOnTimeUs));
    simHelper.SetParetoHurst(paretoHurst);
    simHelper.SetHostQueueDiscBytes(static_cast<uint64_t>(hostQueueMb) << 20);
    ConfigBufferManagement(simHelper, bm, sramBufferNum);
    simHelper.SetTrafficMatrixScenario(scenario);

    if (enableTracing)
    {
        std::vector<uint32_t> tracePorts;
        const uint32_t portsToTrace = std::min(tracePortCount, scenario.numPorts);
        for (uint32_t port = 0; port < portsToTrace; ++port)
        {
            tracePorts.push_back(port);
        }
        simHelper.SetTracePorts(tracePorts);
        simHelper.EnableAllTracing(MicroSeconds(measureWindowUs));
    }

    simHelper.Run();

    return 0;
}

} // namespace ns3::hb::matrixtest

#endif /* STAR_SIM_TEST_03_MATRIX_COMMON_H */
