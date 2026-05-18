#include "matrix-star-sim-helper.h"

#include "../applications/traffic-matrix-app-helper.h"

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
      m_meanOnTime(MicroSeconds(50)),
      m_paretoHurst(0.8)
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
MatrixStarSimHelper::SetMeanOnTime(Time meanOnTime)
{
    m_meanOnTime = meanOnTime;
}

void
MatrixStarSimHelper::SetParetoHurst(double hurst)
{
    m_paretoHurst = hurst;
}

void
MatrixStarSimHelper::CreateTraffic()
{
    NS_ABORT_MSG_IF(!m_hasScenario, "Traffic matrix scenario must be loaded before CreateTraffic");
    NS_ABORT_MSG_IF(m_socketType != "udp", "MatrixStarSimHelper currently supports UDP traffic only");

    const auto plans = BuildRandomizedUdpMatrixFlowPlans(m_scenario,
                                                         m_pktSize,
                                                         m_matrixRateScale,
                                                         m_routerRecvLinkCapacity.GetBitRate() / 1e9,
                                                         m_meanOnTime,
                                                         m_paretoHurst);
    for (const auto& plan : plans)
    {
        for (const auto& interval : plan.intervals)
        {
            const std::string onTime =
                "ns3::ParetoRandomVariable[Scale=" +
                std::to_string(interval.paretoScaleSeconds) + "|Shape=" +
                std::to_string(interval.paretoShape) + "]";
            const std::string offTime =
                interval.meanOffTimeSeconds <= 0.0
                    ? "ns3::ConstantRandomVariable[Constant=0]"
                    : "ns3::ExponentialRandomVariable[Mean=" +
                          std::to_string(interval.meanOffTimeSeconds) + "]";
            AddFlow(plan.srcId,
                    plan.dstId,
                    interval.startTime,
                    interval.stopTime,
                    interval.onRate,
                    0,
                    onTime,
                    offTime,
                    plan.pktSize);
        }
    }

    StarSimHelper::CreateTraffic();
}

} // namespace hb

} // namespace ns3
