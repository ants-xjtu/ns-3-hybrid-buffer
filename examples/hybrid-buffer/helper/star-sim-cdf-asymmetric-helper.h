#ifndef HYBRID_BUFFER_STAR_SIMULATION_CDF_HELPER_H
#define HYBRID_BUFFER_STAR_SIMULATION_CDF_HELPER_H

#include "star-sim-base.h"
#include "cdf.h"

#include "ns3/core-module.h"

#include <algorithm>

namespace ns3
{

namespace hb
{

class StarSimCDFAsymmetricHelper : public StarSimBase
{
  public:
    StarSimCDFAsymmetricHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimCDFAsymmetricHelper() override;

    void ConfigTraffic() override;
    void ConfigTraffic(double load, std::string flowSizeCdfFile, Time duration, Time Off, uint32_t round);
    void ConfigTraffic(double load, std::string flowSizeCdfFile, Time duration);
    void CreateTraffic() override;
    void CreateNormalTraffic();
    void CreateCDFTraffic();
    void ConfigCDFTraffic(uint32_t cdfReceivers, Time cdfStart);

    double GetFlowArrivalRate() 
    {
        double flowRate = m_load * m_sendLinkCapacity.GetBitRate();
        flowRate = flowRate / (m_flowSizeCdf.GetMean() * 8.0);
        return flowRate;    
    }
 
    void SetupRouterPacketFilter() override;
    
    void SetupRouterPacketFilterCS7();
  protected:
    //Trafic
    double m_load;
    std::string m_flowSizeCdfFile;
    Time m_trafficDuration;
    Time m_trafficOff;
    Time m_cdfStartTime;
    uint32_t m_cdfSenders;
    uint32_t m_onOffRound;
    uint32_t m_cdfReceivers;

    CdfDistribution m_flowSizeCdf;
    Ptr<EmpiricalRandomVariable> m_rvFlowSizeCdf;
    Ptr<ExponentialRandomVariable> m_rvFlowInterval;
};

} // namespace hb

} // namespace ns3

#endif
