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
#include <numeric>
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

    ns3::hb::TrafficMatrixScenario balancedScenario{};
    balancedScenario.numPorts = 3;
    balancedScenario.portRateGbps = 100.0;
    balancedScenario.numEpochs = 1;
    balancedScenario.epochDuration = MicroSeconds(100);
    balancedScenario.mode = "balanced_incast";

    ns3::hb::TrafficMatrixEpoch balancedEpoch{};
    balancedEpoch.epochIndex = 0;
    balancedEpoch.startTime = MicroSeconds(0);
    balancedEpoch.stopTime = MicroSeconds(100);
    balancedEpoch.rateGbps = {{0.0, 80.0, 0.0},
                              {0.0, 0.0, 80.0},
                              {0.0, 80.0, 0.0}};
    balancedScenario.epochs.push_back(balancedEpoch);
    ns3::hb::ValidateTrafficMatrixScenario(balancedScenario, "balanced_incast_self_test");
    balancedScenario.mode = "zipf_incast";
    ns3::hb::ValidateTrafficMatrixScenario(balancedScenario, "zipf_incast_self_test");
    balancedScenario.mode = "group_weighted";
    ns3::hb::ValidateTrafficMatrixScenario(balancedScenario, "group_weighted_self_test");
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
RunMatrixCapacityToleranceSelfTest()
{
    ns3::hb::TrafficMatrixScenario scenario{};
    scenario.numPorts = 2;
    scenario.portRateGbps = 40.0;
    scenario.numEpochs = 1;
    scenario.epochDuration = MicroSeconds(100);
    scenario.mode = "feasible";

    ns3::hb::TrafficMatrixEpoch epoch{};
    epoch.epochIndex = 0;
    epoch.startTime = Seconds(0);
    epoch.stopTime = MicroSeconds(100);
    epoch.rateGbps = {{0.0, 40.0 + 4.65e-9}, {0.0, 0.0}};
    scenario.epochs.push_back(epoch);

    ns3::hb::ValidateTrafficMatrixScenario(scenario, "capacity_tolerance_self_test");
}

static void
RunTrafficMatrixPortReductionSelfTest()
{
    ns3::hb::TrafficMatrixScenario scenario{};
    scenario.numPorts = 4;
    scenario.portRateGbps = 200.0;
    scenario.numEpochs = 1;
    scenario.epochDuration = MicroSeconds(100);
    scenario.mode = "oversubscribed_dst";

    ns3::hb::TrafficMatrixEpoch epoch{};
    epoch.epochIndex = 0;
    epoch.startTime = Seconds(0);
    epoch.stopTime = MicroSeconds(100);
    epoch.rateGbps = std::vector<std::vector<double>>(4, std::vector<double>(4, 0.0));
    epoch.rateGbps[0][1] = 80.0;
    epoch.rateGbps[0][2] = 1.0;
    epoch.rateGbps[0][3] = 5.0;
    epoch.rateGbps[1][3] = 1.0;
    epoch.rateGbps[2][3] = 20.0;
    scenario.epochs.push_back(epoch);

    const auto selection = ns3::hb::ReduceTrafficMatrixPorts(scenario, 2);
    NS_ABORT_MSG_IF(selection.originalPortToReducedPort.size() != 4,
                    "expected every original port to have a reduced-port mapping");
    NS_ABORT_MSG_IF(selection.scenario.numPorts != 2,
                    "expected reduced scenario to have two ports");
    std::vector<uint32_t> mappedPortCounts(2, 0);
    for (uint32_t reducedPort : selection.originalPortToReducedPort)
    {
        NS_ABORT_MSG_IF(reducedPort >= 2, "reduced port index is out of range");
        ++mappedPortCounts[reducedPort];
    }
    NS_ABORT_MSG_IF(mappedPortCounts[0] == 0 || mappedPortCounts[1] == 0,
                    "communication-aware mapping must use every reduced port");
    const std::vector<uint32_t> expectedMapping{0, 1, 0, 1};
    NS_ABORT_MSG_IF(selection.originalPortToReducedPort != expectedMapping,
                    "unexpected communication-aware reduced-port mapping");
    const auto& reducedRates = selection.scenario.epochs[0].rateGbps;
    const double externalTotal =
        std::accumulate(reducedRates[0].begin(), reducedRates[0].end(), 0.0) +
        std::accumulate(reducedRates[1].begin(), reducedRates[1].end(), 0.0);
    NS_ABORT_MSG_IF(std::abs(externalTotal - 105.0) > 1e-9,
                    "group-internal traffic must be removed from the reduced matrix");
    for (uint32_t row = 0; row < 2; ++row)
    {
        const auto& rates = selection.scenario.epochs[0].rateGbps[row];
        NS_ABORT_MSG_IF(rates[row] != 0.0, "reduced matrix must retain a zero diagonal");
        NS_ABORT_MSG_IF(std::accumulate(rates.begin(), rates.end(), 0.0) > 200.0 + 1e-9,
                        "reduced matrix row exceeds port capacity");
    }
    const auto expandedSelection = ns3::hb::ReduceTrafficMatrixPorts(scenario, 6);
    NS_ABORT_MSG_IF(expandedSelection.scenario.numPorts != 6,
                    "expanded scenario must have six logical ports");
    for (uint32_t port = 0; port < scenario.numPorts; ++port)
    {
        NS_ABORT_MSG_IF(expandedSelection.originalPortToReducedPort[port] != port,
                        "original ports must map one-to-one when logical ports are expanded");
        for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
        {
            NS_ABORT_MSG_IF(expandedSelection.scenario.epochs[0].rateGbps[port][dst] !=
                                scenario.epochs[0].rateGbps[port][dst],
                            "expanded matrix must preserve original host traffic");
        }
    }
    for (uint32_t port = scenario.numPorts; port < expandedSelection.scenario.numPorts; ++port)
    {
        for (double rate : expandedSelection.scenario.epochs[0].rateGbps[port])
        {
            NS_ABORT_MSG_IF(rate != 0.0, "extra logical ports must remain idle");
        }
    }
    for (uint32_t src = 0; src < expandedSelection.scenario.numPorts; ++src)
    {
        for (uint32_t dst = scenario.numPorts; dst < expandedSelection.scenario.numPorts; ++dst)
        {
            NS_ABORT_MSG_IF(expandedSelection.scenario.epochs[0].rateGbps[src][dst] != 0.0,
                            "extra logical ports must not receive traffic");
        }
    }
}

static void
RunMatrixDestinationStartSelfTest()
{
    ns3::hb::TrafficMatrixScenario scenario{};
    scenario.numPorts = 3;
    scenario.portRateGbps = 100.0;
    scenario.numEpochs = 1;
    scenario.epochDuration = MicroSeconds(100);
    scenario.mode = "oversubscribed_dst";

    ns3::hb::TrafficMatrixEpoch epoch{};
    epoch.epochIndex = 0;
    epoch.startTime = MicroSeconds(0);
    epoch.stopTime = MicroSeconds(100);
    epoch.rateGbps = std::vector<std::vector<double>>(3, std::vector<double>(3, 0.0));
    epoch.rateGbps[0][2] = 10.0;
    epoch.rateGbps[1][2] = 20.0;
    scenario.epochs.push_back(epoch);

    const auto randomizedPlans = ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario,
                                                                            1000,
                                                                            2.0,
                                                                            100.0,
                                                                            Seconds(0),
                                                                            MicroSeconds(200),
                                                                            true,
                                                                            MicroSeconds(10));

    NS_ABORT_MSG_IF(randomizedPlans.size() != 2, "expected two destination-grouped plans");
    const auto& firstPlan = randomizedPlans[0];
    const auto& secondPlan = randomizedPlans[1];
    NS_ABORT_MSG_IF(firstPlan.srcId != 0 || firstPlan.dstId != 2 || secondPlan.srcId != 1 ||
                        secondPlan.dstId != 2,
                    "expected plans 0->2 and 1->2");
    NS_ABORT_MSG_IF(firstPlan.startTime != secondPlan.startTime,
                    "expected flows sharing a destination to use the same random start time");
    NS_ABORT_MSG_IF(firstPlan.startTime < Seconds(0) || firstPlan.startTime > MicroSeconds(60),
                    "expected the shared start time to leave room for every flow");
    NS_ABORT_MSG_IF(secondPlan.startTime < Seconds(0) || secondPlan.startTime > MicroSeconds(60),
                    "expected second flow start time to leave room for its transmission");
    NS_ABORT_MSG_IF(firstPlan.stopTime != MicroSeconds(200),
                    "expected each flow to stop at the global simulation stop time");
    NS_ABORT_MSG_IF(firstPlan.onRate.GetBitRate() != 100000000000ULL,
                    "expected on-rate to use the sender line-rate before app-rate conversion");
    NS_ABORT_MSG_IF(std::abs(firstPlan.targetMeanRateGbps - 20.0) > 1e-12 ||
                        std::abs(secondPlan.targetMeanRateGbps - 40.0) > 1e-12,
                    "expected the scaled matrix rate to determine each flow byte budget");
    NS_ABORT_MSG_IF(firstPlan.targetWireBytes != 250000 || secondPlan.targetWireBytes != 500000,
                    "expected MaxBytes budgets to preserve the matrix epoch byte volumes");

    auto multiDestinationScenario = scenario;
    multiDestinationScenario.epochs[0].rateGbps[2][1] = 10.0;
    const auto multiDestinationPlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(multiDestinationScenario,
                                                   1000,
                                                   2.0,
                                                   100.0,
                                                   Seconds(0),
                                                   MicroSeconds(200),
                                                   true,
                                                   MicroSeconds(10));

    NS_ABORT_MSG_IF(multiDestinationPlans.size() != 3,
                    "expected plans for two active destinations");
    const auto& otherDestinationPlan = multiDestinationPlans[2];
    NS_ABORT_MSG_IF(otherDestinationPlan.srcId != 2 || otherDestinationPlan.dstId != 1,
                    "expected the third plan to target the other destination");
    NS_ABORT_MSG_IF(multiDestinationPlans[0].startTime != multiDestinationPlans[1].startTime,
                    "expected the first destination to retain one shared start time");
    NS_ABORT_MSG_IF(multiDestinationPlans[0].startTime == otherDestinationPlan.startTime,
                    "expected different destinations to use different random start times");

    const auto autoMeanPlans = ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario,
                                                                          1000,
                                                                          2.0,
                                                                          100.0,
                                                                          Seconds(0),
                                                                          MicroSeconds(200),
                                                                          true,
                                                                          TimeStep(0));
    const auto explicitAutoMeanPlans = ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario,
                                                                                  1000,
                                                                                  2.0,
                                                                                  100.0,
                                                                                  Seconds(0),
                                                                                  MicroSeconds(200),
                                                                                  true,
                                                                                  MicroSeconds(50));
    NS_ABORT_MSG_IF(autoMeanPlans.size() != explicitAutoMeanPlans.size(),
                    "expected auto and explicit auto-equivalent plans to have equal sizes");
    for (std::size_t index = 0; index < autoMeanPlans.size(); ++index)
    {
        NS_ABORT_MSG_IF(autoMeanPlans[index].startTime != explicitAutoMeanPlans[index].startTime,
                        "expected auto mean to equal matrix duration divided by active flows");
    }

    const auto zeroStartPlans = ns3::hb::BuildRandomizedUdpMatrixFlowPlans(scenario,
                                                                           1000,
                                                                           2.0,
                                                                           100.0,
                                                                           Seconds(0),
                                                                           MicroSeconds(200),
                                                                           false,
                                                                           TimeStep(0));
    NS_ABORT_MSG_IF(zeroStartPlans.size() != 2, "expected two zero-start plans");
    for (const auto& plan : zeroStartPlans)
    {
        NS_ABORT_MSG_IF(plan.startTime != Seconds(0),
                        "expected every flow to start at simulation time zero");
    }

    const uint32_t originalSeed = ns3::RngSeedManager::GetSeed();
    const uint64_t originalRun = ns3::RngSeedManager::GetRun();
    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);

    auto loadAwareScenario = scenario;
    loadAwareScenario.epochs[0].rateGbps[0][2] = 10.0;
    loadAwareScenario.epochs[0].rateGbps[1][2] = 90.0;
    const auto loadAwarePlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(loadAwareScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   MicroSeconds(200),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE,
                                                   MicroSeconds(40));
    const auto repeatedLoadAwarePlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(loadAwareScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   MicroSeconds(200),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE,
                                                   MicroSeconds(40));
    NS_ABORT_MSG_IF(loadAwarePlans.size() != 2,
                    "expected two destination-grouped load-aware plans");
    NS_ABORT_MSG_IF(loadAwarePlans[0].dstId != 2 || loadAwarePlans[1].dstId != 2,
                    "expected load-aware plans to share one output link");
    NS_ABORT_MSG_IF(loadAwarePlans[0].srcId != 0 || loadAwarePlans[1].srcId != 1,
                    "expected load-aware plans to retain their source identities");
    for (std::size_t index = 0; index < loadAwarePlans.size(); ++index)
    {
        NS_ABORT_MSG_IF(
            loadAwarePlans[index].startTime != repeatedLoadAwarePlans[index].startTime,
            "expected load-aware order and gaps to be deterministic for a fixed seed/run");
    }

    bool observedNonSourceOrder = loadAwarePlans[0].startTime > loadAwarePlans[1].startTime;
    for (uint64_t run = 2; run <= 32 && !observedNonSourceOrder; ++run)
    {
        ns3::RngSeedManager::SetRun(run);
        const auto plansForRun =
            ns3::hb::BuildRandomizedUdpMatrixFlowPlans(loadAwareScenario,
                                                       1000,
                                                       1.0,
                                                       100.0,
                                                       Seconds(0),
                                                       MicroSeconds(200),
                                                       ns3::hb::MatrixFlowStartMode::LOAD_AWARE,
                                                       MicroSeconds(40));
        observedNonSourceOrder = plansForRun[0].startTime > plansForRun[1].startTime;
    }
    NS_ABORT_MSG_IF(!observedNonSourceOrder,
                    "expected load-aware ordering to differ from fixed source order");
    NS_ABORT_MSG_IF(loadAwarePlans[0].startTime < Seconds(0) ||
                        loadAwarePlans[0].startTime > MicroSeconds(190) ||
                        loadAwarePlans[1].startTime < Seconds(0) ||
                        loadAwarePlans[1].startTime > MicroSeconds(110),
                    "expected suffix minimum bound to constrain every destination start");

    auto incastScenario = loadAwareScenario;
    incastScenario.epochs[0].rateGbps[2][1] = 10.0;
    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);
    const auto incastPlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(incastScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   MicroSeconds(200),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST,
                                                   TimeStep(0),
                                                   100.0);
    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);
    const auto repeatedIncastPlans =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(incastScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   MicroSeconds(200),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST,
                                                   TimeStep(0),
                                                   100.0);
    NS_ABORT_MSG_IF(incastPlans.size() != 3,
                    "expected load-aware-incast plans for two destinations");
    NS_ABORT_MSG_IF(incastPlans[0].dstId != 2 || incastPlans[1].dstId != 2 ||
                        incastPlans[2].dstId != 1,
                    "expected load-aware-incast destination grouping");
    NS_ABORT_MSG_IF(incastPlans[0].startTime != incastPlans[1].startTime,
                    "expected load-aware-incast flows sharing a destination to start together");
    NS_ABORT_MSG_IF(incastPlans[0].startTime == incastPlans[2].startTime,
                    "expected different destinations to use independent random streams");
    NS_ABORT_MSG_IF(incastPlans[0].startTime < Seconds(0) ||
                        incastPlans[0].startTime > MicroSeconds(110) ||
                        incastPlans[1].startTime < Seconds(0) ||
                        incastPlans[1].startTime > MicroSeconds(110) ||
                        incastPlans[2].startTime < Seconds(0) ||
                        incastPlans[2].startTime > MicroSeconds(190),
                    "expected load-aware-incast starts to respect each destination bound");
    for (std::size_t index = 0; index < incastPlans.size(); ++index)
    {
        NS_ABORT_MSG_IF(incastPlans[index].startTime != repeatedIncastPlans[index].startTime,
                        "expected load-aware-incast starts to be reproducible for a fixed "
                        "seed/run");
    }

    auto incastMeanScenario = scenario;
    incastMeanScenario.epochDuration = Seconds(1);
    incastMeanScenario.epochs[0].stopTime = Seconds(1);
    incastMeanScenario.epochs[0].rateGbps =
        std::vector<std::vector<double>>(3, std::vector<double>(3, 0.0));
    incastMeanScenario.epochs[0].rateGbps[0][2] = 1.0;

    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);
    const auto onePlanIncast =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(incastMeanScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   Seconds(1),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST,
                                                   TimeStep(0),
                                                   100.0);

    incastMeanScenario.epochs[0].rateGbps[1][2] = 1.0;
    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);
    const auto twoPlanIncast =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(incastMeanScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   Seconds(1),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST,
                                                   TimeStep(0),
                                                   100.0);
    NS_ABORT_MSG_IF(onePlanIncast.size() != 1 || twoPlanIncast.size() != 2,
                    "expected one-plan and two-plan incast comparisons");
    NS_ABORT_MSG_IF(onePlanIncast[0].startTime <= Seconds(0) ||
                        twoPlanIncast[0].startTime <= Seconds(0),
                    "expected positive incast samples inside the safe windows");
    const double oneSafeWindowSeconds = 1.0 - 0.01;
    const double twoSafeWindowSeconds = 1.0 - 0.02;
    NS_ABORT_MSG_IF(std::abs(twoPlanIncast[0].startTime.GetSeconds() /
                                 onePlanIncast[0].startTime.GetSeconds() -
                             twoSafeWindowSeconds / oneSafeWindowSeconds) >
                        1e-8,
                    "expected load-aware-incast offset to scale with the safe window: one="
                        << onePlanIncast[0].startTime.GetSeconds() << " two="
                        << twoPlanIncast[0].startTime.GetSeconds());
    NS_ABORT_MSG_IF(twoPlanIncast[0].startTime != twoPlanIncast[1].startTime,
                    "expected the destination plan count comparison to retain a shared start");

    auto sameBytesIncastScenario = incastMeanScenario;
    sameBytesIncastScenario.epochs[0].rateGbps[0][2] = 0.5;
    sameBytesIncastScenario.epochs[0].rateGbps[1][2] = 0.5;
    ns3::RngSeedManager::SetSeed(1);
    ns3::RngSeedManager::SetRun(1);
    const auto sameBytesTwoPlanIncast =
        ns3::hb::BuildRandomizedUdpMatrixFlowPlans(sameBytesIncastScenario,
                                                   1000,
                                                   1.0,
                                                   100.0,
                                                   Seconds(0),
                                                   Seconds(1),
                                                   ns3::hb::MatrixFlowStartMode::LOAD_AWARE_INCAST,
                                                   TimeStep(0),
                                                   100.0);
    NS_ABORT_MSG_IF(sameBytesTwoPlanIncast.size() != 2,
                    "expected two flows for the same-byte incast comparison");
    NS_ABORT_MSG_IF(sameBytesTwoPlanIncast[0].startTime != onePlanIncast[0].startTime,
                    "expected equal batch bytes to produce the same incast offset");
    NS_ABORT_MSG_IF(sameBytesTwoPlanIncast[0].startTime != sameBytesTwoPlanIncast[1].startTime,
                    "expected equal-byte incast flows to share one start time");

    ns3::RngSeedManager::SetSeed(originalSeed);
    ns3::RngSeedManager::SetRun(originalRun);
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
    bool destinationStartSelfTest = false;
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
    cmd.AddValue("DestinationStartSelfTest",
                 "Run randomized OnOff matrix planner self-test mode.",
                 destinationStartSelfTest);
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
        RunMatrixCapacityToleranceSelfTest();
        RunTrafficMatrixPortReductionSelfTest();
        return 0;
    }

    if (destinationStartSelfTest)
    {
        RunMatrixDestinationStartSelfTest();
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
