#include "matrix-star-sim-helper.h"

#include "../applications/traffic-matrix-app-helper.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ns3
{

namespace hb
{

MatrixStarSimHelper::MatrixStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_hasScenario(false),
      m_pktSize(0),
      m_matrixRateScale(1.0),
      m_flowStartMode(MatrixFlowStartMode::RANDOM),
      m_flowStartMean(TimeStep(0))
{
}

MatrixStarSimHelper::~MatrixStarSimHelper() = default;

void
MatrixStarSimHelper::LoadTrafficMatrixFile(const std::string& path)
{
    m_scenario = LoadTrafficMatrixScenario(path);
    m_hasScenario = true;
}

void
MatrixStarSimHelper::SetTrafficMatrixScenario(const TrafficMatrixScenario& scenario)
{
    m_scenario = scenario;
    m_hasScenario = true;
}

void
MatrixStarSimHelper::SetPktSize(uint32_t size)
{
    m_pktSize = size;
}

void
MatrixStarSimHelper::SetMatrixRateScale(double scale)
{
    m_matrixRateScale = scale;
}

void
MatrixStarSimHelper::SetRandomizeFlowStartTimes(bool enabled)
{
    m_flowStartMode = enabled ? MatrixFlowStartMode::RANDOM : MatrixFlowStartMode::ZERO;
}

void
MatrixStarSimHelper::SetFlowStartMode(MatrixFlowStartMode mode)
{
    m_flowStartMode = mode;
}

void
MatrixStarSimHelper::SetFlowStartMean(Time mean)
{
    m_flowStartMean = mean;
}

void
MatrixStarSimHelper::CreateTraffic()
{
    NS_ABORT_MSG_IF(!m_hasScenario, "Traffic matrix scenario must be loaded before CreateTraffic");
    NS_ABORT_MSG_IF(m_socketType != "udp",
                    "MatrixStarSimHelper currently supports UDP traffic only");

    const auto plans =
        BuildRandomizedUdpMatrixFlowPlans(m_scenario,
                                          m_pktSize,
                                          m_matrixRateScale,
                                          m_routerRecvLinkCapacity.GetBitRate() / 1e9,
                                          m_startTime,
                                          m_stopTime,
                                          m_flowStartMode,
                                          m_flowStartMean,
                                          m_routerSendLinkCapacity.GetBitRate() / 1e9);
    for (const auto& plan : plans)
    {
        const std::string onTime = "ns3::ConstantRandomVariable[Constant=" +
                                   std::to_string((plan.stopTime - plan.startTime).GetSeconds()) +
                                   "]";
        const std::string offTime = "ns3::ConstantRandomVariable[Constant=0]";
        const long double payloadBudget = static_cast<long double>(plan.targetWireBytes) *
                                          static_cast<long double>(plan.pktSize) /
                                          static_cast<long double>(m_mtu_bytes);
        const uint64_t maxBytes = std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(payloadBudget)));
        AddFlow(plan.srcId,
                plan.dstId,
                plan.startTime,
                plan.stopTime,
                plan.onRate,
                maxBytes,
                onTime,
                offTime,
                plan.pktSize);
    }

    StarSimHelper::CreateTraffic();
}

} // namespace hb

} // namespace ns3
