#include "matrix-star-sim-helper.h"

#include "../applications/matrix-udp-application.h"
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
    NS_ABORT_MSG_IF(m_socketType != "udp", "MatrixStarSimHelper currently supports UDP traffic only");

    const auto plans = BuildUdpMatrixFlowPlans(m_scenario, m_pktSize);
    for (const auto& plan : plans)
    {
        uint16_t listenPort = m_listenPorts[plan.dstId];
        m_listenPorts[plan.dstId]++;

        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
        ApplicationContainer sinkApp = sinkHelper.Install(m_host.Get(plan.dstId));
        sinkApp.Start(m_startTime);
        sinkApp.Stop(m_stopTime);
        m_sinkApps.push_back(sinkApp);

        Ptr<MatrixUdpApplication> sourceApp = CreateObject<MatrixUdpApplication>();
        sourceApp->SetRemote(
            InetSocketAddress(m_hostInterfaces.GetAddress(plan.dstId), listenPort));
        sourceApp->SetPacketSize(plan.pktSize ? plan.pktSize : GetPayloadSize("udp"));
        for (const auto& interval : plan.intervals)
        {
            sourceApp->AddInterval(interval.startTime,
                                   interval.stopTime,
                                   ConvertPhyRateToAppRate(interval.rate));
        }

        m_host.Get(plan.srcId)->AddApplication(sourceApp);
        sourceApp->SetStartTime(m_startTime);
        sourceApp->SetStopTime(m_stopTime);
        m_sourceApps.push_back(ApplicationContainer(sourceApp));
    }
}

} // namespace hb

} // namespace ns3
