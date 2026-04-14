#include "relative-port-udp-star-sim-helper.h"

#include "../applications/incremental-udp-application.h"

namespace ns3
{

namespace hb
{

RelativePortUdpStarSimHelper::RelativePortUdpStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_hasScenario(false),
      m_pktSize(0)
{
}

RelativePortUdpStarSimHelper::~RelativePortUdpStarSimHelper() = default;

void
RelativePortUdpStarSimHelper::SetScenario(const RelativePortTrafficScenario& scenario)
{
    m_scenario = scenario;
    m_hasScenario = true;
}

void
RelativePortUdpStarSimHelper::SetPktSize(uint32_t size)
{
    m_pktSize = size;
}

void
RelativePortUdpStarSimHelper::CreateTraffic()
{
    NS_ABORT_MSG_IF(!m_hasScenario, "Relative-port traffic scenario must be set before CreateTraffic");
    NS_ABORT_MSG_IF(m_socketType != "udp", "RelativePortUdpStarSimHelper only supports UDP traffic");
    NS_ABORT_MSG_IF(m_scenario.numPorts != m_nHost,
                    "Scenario port count " << m_scenario.numPorts
                                           << " must match configured host count " << m_nHost);

    const uint32_t payload = m_pktSize ? m_pktSize : GetPayloadSize(m_socketType);
    for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (src == dst || m_scenario.flows[src][dst].events.empty())
            {
                continue;
            }

            uint16_t listenPort = m_listenPorts[dst];
            m_listenPorts[dst]++;

            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory",
                                        InetSocketAddress(Ipv4Address::GetAny(), listenPort));
            ApplicationContainer sinkApp = sinkHelper.Install(m_host.Get(dst));
            sinkApp.Start(m_startTime);
            sinkApp.Stop(m_stopTime);

            Ptr<IncrementalUdpApplication> sourceApp = CreateObject<IncrementalUdpApplication>();
            sourceApp->SetRemote(InetSocketAddress(m_hostInterfaces.GetAddress(dst), listenPort));
            sourceApp->SetPacketSize(payload);
            m_host.Get(src)->AddApplication(sourceApp);
            sourceApp->SetStartTime(m_startTime);
            sourceApp->SetStopTime(m_stopTime);

            for (const auto& event : m_scenario.flows[src][dst].events)
            {
                Simulator::Schedule(event.time,
                                    &IncrementalUdpApplication::AddBytes,
                                    sourceApp,
                                    event.bytes);
            }

            m_sinkApps.push_back(sinkApp);
            m_sourceApps.emplace_back(sourceApp);
        }
    }
}

} // namespace hb

} // namespace ns3
