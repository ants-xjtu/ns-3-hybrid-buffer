/*
 * Copyright (c) 2026
 */

#include "../applications/traffic-matrix-scenario.h"
#include "../applications/traffic-matrix-app-helper.h"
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

static void
RunMatrixPlannerSelfTest()
{
    ns3::hb::TrafficMatrixScenario scenario{};
    scenario.numPorts = 3;
    scenario.portRateGbps = 100.0;
    scenario.numEpochs = 3;
    scenario.epochDuration = MicroSeconds(100);
    scenario.mode = "oversubscribed_dst";

    for (uint32_t epochIndex = 0; epochIndex < 3; ++epochIndex)
    {
        ns3::hb::TrafficMatrixEpoch epoch{};
        epoch.epochIndex = epochIndex;
        epoch.startTime = MicroSeconds(epochIndex * 100);
        epoch.stopTime = MicroSeconds((epochIndex + 1) * 100);
        epoch.rateGbps = std::vector<std::vector<double>>(3, std::vector<double>(3, 0.0));
        scenario.epochs.push_back(epoch);
    }

    scenario.epochs[0].rateGbps[0][1] = 10.0;
    scenario.epochs[1].rateGbps[0][1] = 20.0;
    scenario.epochs[2].rateGbps[0][1] = 0.0;
    scenario.epochs[2].rateGbps[2][1] = 30.0;
    scenario.epochs[1].rateGbps[1][2] = 0.00000031658;

    const auto plans = ns3::hb::BuildUdpMatrixFlowPlans(scenario, 1000);
    NS_ABORT_MSG_IF(plans.size() != 3,
                    "expected plans for 0->1, 1->2, and 2->1");
    NS_ABORT_MSG_IF(plans[0].srcId != 0 || plans[0].dstId != 1,
                    "expected first plan to be 0->1");
    NS_ABORT_MSG_IF(plans[0].intervals.size() != 2,
                    "expected 0->1 to keep two scheduled intervals");
    NS_ABORT_MSG_IF(plans[1].srcId != 1 || plans[1].dstId != 2,
                    "expected second plan to be 1->2");
    NS_ABORT_MSG_IF(plans[1].intervals.size() != 1,
                    "expected 1->2 to keep one scheduled interval");
    NS_ABORT_MSG_IF(plans[1].intervals[0].rate.GetBitRate() == 0,
                    "expected tiny non-zero Gbps rate to remain non-zero after planning");
    NS_ABORT_MSG_IF(plans[2].srcId != 2 || plans[2].dstId != 1,
                    "expected third plan to be 2->1");
    NS_ABORT_MSG_IF(plans[2].intervals.size() != 1,
                    "expected 2->1 to keep one scheduled interval");
}

static void
RunMatrixRandomizedOnOffSelfTest()
{
    ns3::hb::TrafficMatrixScenario scenario{};
    scenario.numPorts = 2;
    scenario.portRateGbps = 100.0;
    scenario.numEpochs = 1;
    scenario.epochDuration = MicroSeconds(100);
    scenario.mode = "oversubscribed_dst";

    ns3::hb::TrafficMatrixEpoch epoch{};
    epoch.epochIndex = 0;
    epoch.startTime = MicroSeconds(0);
    epoch.stopTime = MicroSeconds(100);
    epoch.rateGbps = std::vector<std::vector<double>>(2, std::vector<double>(2, 0.0));
    epoch.rateGbps[0][1] = 10.0;
    scenario.epochs.push_back(epoch);

    const auto randomizedPlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario, 1000, 2.0, 100.0, MicroSeconds(50), 0.8);

    NS_ABORT_MSG_IF(randomizedPlans.size() != 1, "expected a single randomized plan");
    const auto& plan = randomizedPlans[0];
    NS_ABORT_MSG_IF(plan.srcId != 0 || plan.dstId != 1, "expected randomized plan 0->1");
    NS_ABORT_MSG_IF(plan.intervals.size() != 1, "expected a single randomized interval");

    const auto& interval = plan.intervals[0];
    NS_ABORT_MSG_IF(interval.onRate.GetBitRate() != 100000000000ULL,
                    "expected on-rate to use the sender line-rate before app-rate conversion");
    NS_ABORT_MSG_IF(std::abs(interval.meanOffTimeSeconds - 0.0002) > 1e-12,
                    "expected off-time mean to preserve 20Gbps average over 100Gbps link");
    NS_ABORT_MSG_IF(std::abs(interval.paretoShape - 1.4) > 1e-12,
                    "expected hurst=0.8 to map to pareto shape 1.4");
    NS_ABORT_MSG_IF(std::abs(interval.paretoScaleSeconds - (50e-6 * (0.4 / 1.4))) > 1e-12,
                    "expected pareto scale to match configured mean on-time");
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
    uint32_t mtu = 1500;
    bool enableTracing = false;
    bool selfTest = false;
    bool plannerSelfTest = false;
    bool randomizedOnOffSelfTest = false;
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
    cmd.AddValue("PlannerSelfTest", "Run matrix flow planner self-test mode.", plannerSelfTest);
    cmd.AddValue("RandomizedOnOffSelfTest",
                 "Run randomized OnOff matrix planner self-test mode.",
                 randomizedOnOffSelfTest);
    cmd.AddValue("ExpectFailureFile",
                 "Path to a matrix file that must fail parser validation.",
                 expectFailureFile);
    cmd.AddValue("PortRate", "Per-port line rate in Gbps. Defaults to the matrix file value.",
                 portRateGbps);
    cmd.AddValue("LinkDelayUs", "One-way link delay in microseconds.", linkDelayUs);
    cmd.AddValue("PktSize", "UDP payload size in bytes used for application sends.", pktSize);
    cmd.AddValue("Mtu", "Link MTU in bytes.", mtu);
    cmd.AddValue("EnableTracing", "Enable high-volume switch tracing for smoke runs.", enableTracing);
    cmd.AddValue("SmokeRun", "Run a small end-to-end backbone smoke simulation.", smokeRun);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        NS_ABORT_MSG_IF(matrixFile.empty(), "SelfTest requires MatrixFile");
        RunMatrixParserSelfTest(matrixFile, invalidDiagonalFile, invalidFeasibleFile);
        return 0;
    }

    if (plannerSelfTest)
    {
        RunMatrixPlannerSelfTest();
        return 0;
    }

    if (randomizedOnOffSelfTest)
    {
        RunMatrixRandomizedOnOffSelfTest();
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
        simHelper.SetMTU(mtu);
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
