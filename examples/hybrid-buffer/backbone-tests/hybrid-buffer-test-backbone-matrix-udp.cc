/*
 * Copyright (c) 2026
 */

#include "../applications/traffic-matrix-scenario.h"
#include "../helper/matrix-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <cmath>
#include <string>

using namespace ns3;

namespace
{

static void
RunMatrixParserSelfTest(const std::string& validFile,
                        const std::string& invalidDiagonalFile,
                        const std::string& invalidFeasibleFile)
{
    NS_ABORT_MSG_IF(invalidDiagonalFile.empty(), "expected invalid diagonal test file");
    NS_ABORT_MSG_IF(invalidFeasibleFile.empty(), "expected invalid feasible test file");

    const auto scenario = ns3::hb::LoadTrafficMatrixScenario(validFile);
    NS_ABORT_MSG_IF(scenario.numPorts != 4, "expected 4 ports in valid matrix self-test");
    NS_ABORT_MSG_IF(scenario.numEpochs != 2, "expected 2 epochs in valid matrix self-test");
    NS_ABORT_MSG_IF(scenario.epochs.size() != 2, "expected 2 parsed epochs in valid matrix self-test");
    NS_ABORT_MSG_IF(std::abs(scenario.epochs[0].rateGbps[0][1] - 10.0) > 1e-9,
                    "expected epoch0[0][1] to equal 10");
    NS_ABORT_MSG_IF(std::abs(scenario.epochs[1].rateGbps[3][0] - 15.0) > 1e-9,
                    "expected epoch1[3][0] to equal 15");
}

} // namespace

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferBackboneMatrixTest");

} // namespace hb

} // namespace ns3

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    std::string matrixFile;
    std::string invalidDiagonalFile;
    std::string invalidFeasibleFile;
    std::string expectFailureFile;
    double portRateGbps = 0.0;
    uint32_t linkDelayUs = 1;
    uint32_t pktSize = 1000;
    bool enableTracing = false;
    bool selfTest = false;
    bool smokeRun = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("MatrixFile", "Path to the valid traffic matrix file.", matrixFile);
    cmd.AddValue("InvalidDiagonalFile",
                 "Path to a traffic matrix file with a diagonal validation error.",
                 invalidDiagonalFile);
    cmd.AddValue("InvalidFeasibleFile",
                 "Path to a traffic matrix file with a feasible-mode validation error.",
                 invalidFeasibleFile);
    cmd.AddValue("SelfTest", "Run parser self-test mode.", selfTest);
    cmd.AddValue("ExpectFailureFile",
                 "Path to a matrix file that must fail parser validation.",
                 expectFailureFile);
    cmd.AddValue("PortRate", "Per-port line rate in Gbps. Defaults to the matrix file value.",
                 portRateGbps);
    cmd.AddValue("LinkDelayUs", "One-way link delay in microseconds.", linkDelayUs);
    cmd.AddValue("PktSize", "MTU / packet size in bytes used for UDP sends.", pktSize);
    cmd.AddValue("EnableTracing", "Enable high-volume switch tracing for smoke runs.", enableTracing);
    cmd.AddValue("SmokeRun", "Run a small end-to-end backbone smoke simulation.", smokeRun);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        NS_ABORT_MSG_IF(matrixFile.empty(), "SelfTest requires MatrixFile");
        RunMatrixParserSelfTest(matrixFile, invalidDiagonalFile, invalidFeasibleFile);
        return 0;
    }

    if (!expectFailureFile.empty())
    {
        (void)ns3::hb::LoadTrafficMatrixScenario(expectFailureFile);
        NS_FATAL_ERROR("expected parser failure did not occur for " << expectFailureFile);
    }

    NS_ABORT_MSG_IF(matrixFile.empty(), "MatrixFile is required");
    const auto scenario = ns3::hb::LoadTrafficMatrixScenario(matrixFile);

    if (smokeRun)
    {
        const double effectivePortRateGbps =
            portRateGbps > 0.0 ? portRateGbps : scenario.portRateGbps;
        NS_ABORT_MSG_IF(std::abs(effectivePortRateGbps - scenario.portRateGbps) > 1e-9,
                        "PortRate must match port_rate_gbps in the matrix file for SmokeRun");

        const Time simStart = Seconds(0);
        const Time simStop = scenario.epochs.back().stopTime + scenario.epochDuration;

        ns3::hb::MatrixStarSimHelper simHelper("backbone-matrix-udp-smoke", simStart, simStop);
        simHelper.ConfigTopology(scenario.numPorts,
                                 DataRate(std::to_string(effectivePortRateGbps) + "Gbps"),
                                 DataRate(std::to_string(effectivePortRateGbps) + "Gbps"),
                                 MicroSeconds(linkDelayUs));
        simHelper.SetMTU(pktSize);
        simHelper.SetPktSize(pktSize);
        simHelper.SetTrafficMatrixScenario(scenario);

        if (enableTracing)
        {
            simHelper.EnableAllTracing(MicroSeconds(10));
        }

        simHelper.Run();
        return 0;
    }

    return 0;
}
