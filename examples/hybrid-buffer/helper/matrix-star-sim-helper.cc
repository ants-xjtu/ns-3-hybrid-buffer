#include "matrix-star-sim-helper.h"

#include "../applications/traffic-matrix-app-helper.h"

namespace ns3
{

namespace hb
{

MatrixStarSimHelper::MatrixStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_hasScenario(false),
      m_pktSize(0)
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
MatrixStarSimHelper::CreateTraffic()
{
    NS_ABORT_MSG_IF(!m_hasScenario, "Traffic matrix scenario must be loaded before CreateTraffic");
    InstallUdpMatrixTraffic(*this, m_scenario, m_pktSize);
}

} // namespace hb

} // namespace ns3
