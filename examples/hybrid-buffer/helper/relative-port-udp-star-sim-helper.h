#ifndef HYBRID_BUFFER_RELATIVE_PORT_UDP_STAR_SIM_HELPER_H
#define HYBRID_BUFFER_RELATIVE_PORT_UDP_STAR_SIM_HELPER_H

#include "../applications/relative-port-traffic-loader.h"
#include "star-sim-helper.h"

namespace ns3
{

namespace hb
{

class RelativePortUdpStarSimHelper : public StarSimHelper
{
  public:
    RelativePortUdpStarSimHelper(std::string simName,
                                 Time start = Seconds(0),
                                 Time stop = Seconds(1));
    ~RelativePortUdpStarSimHelper() override;

    void SetScenario(const RelativePortTrafficScenario& scenario);
    void SetPktSize(uint32_t size);
    void SetAggregateFlows(bool aggregate);
    void SetRandomizeFlowStartTimes(bool randomize);
    void SetLoadAwareFlowStartTimes(bool loadAware);
    void SetLoadAwareIncastFlowStartTimes(bool loadAwareIncast);
    void SetFlowStartMean(Time mean);
    void CreateTraffic() override;

    void SetupRouterPacketFilter() override;

  private:
    RelativePortTrafficScenario m_scenario;
    bool m_hasScenario;
    bool m_aggregateFlows;
    bool m_randomizeFlowStartTimes;
    bool m_loadAwareFlowStartTimes;
    bool m_loadAwareIncastFlowStartTimes;
    Time m_flowStartMean;
    uint32_t m_pktSize;
};

} // namespace hb

} // namespace ns3

#endif
