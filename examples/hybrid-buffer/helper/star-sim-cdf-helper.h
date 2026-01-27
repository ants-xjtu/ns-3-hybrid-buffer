#ifndef HYBRID_BUFFER_STAR_SIMULATION_CDF_HELPER_H
#define HYBRID_BUFFER_STAR_SIMULATION_CDF_HELPER_H

#include "star-sim-base.h"
#include "cdf.h"

namespace ns3
{

namespace hb
{

class StarSimCDFHelper : public StarSimBase
{
  public:
    StarSimCDFHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimCDFHelper() override;

    void ConfigTraffic() override;
    void CreateTraffic() override;

    void ConfigNormalTraffic(double load, std::string flowSizeCdfFile, Time duration);
    void ConfigIncastTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders);
    
    void CreateNormalCDFTraffic();
    void CreateIncastCDFTraffic();
    
    double GetFlowArrivalRate(CdfDistribution flowSizeCdf, double load) 
    {
        double flowRate = load * m_routerRecvLinkCapacity.GetBitRate();
        flowRate = flowRate / (flowSizeCdf.GetMean() * 8.0);
        return flowRate;    
    }

    void SetupRouterPacketFilter() override;
    void SetupRouterPacketFilter8COS(); // classify flow into 8 clos
    void SetupRouterPacketFilterDefault(); // all flow to clos 2
  private:
    void SetupDefaultTraffic();
  protected:
    static const uint64_t NORMALCDFSTARTPORT = 5000;
    static const uint64_t BURSTCDFSTARTPORT = 20010;
    static const uint64_t PORTEND = 65530;
    //Trafic
    double m_normalLoad;
    double m_burstLoad;
    std::string m_flowSizeNormalCdfFile;
    std::string m_flowSizeBurstCdfFile;
    // cdf traffic.
    Time m_normalTrafficDuration;
    Time m_burstTrafficDuration;
    Time m_cdfStartTime;
    // cdf Burst.
    uint32_t m_cdfBurstSender;

    CdfDistribution m_normalFlowSizeCdf;
    CdfDistribution m_burstFlowSizeCdf;
    Ptr<EmpiricalRandomVariable> m_rvNormalFlowSizeCdf;
    Ptr<ExponentialRandomVariable> m_rvNormalFlowInterval;
    Ptr<EmpiricalRandomVariable> m_rvBurstFlowSizeCdf;
    Ptr<ExponentialRandomVariable> m_rvBurstFlowInterval;
};
} // namespace hb

} // namespace ns3

#endif // HYBRID_BUFFER_STAR_SIMULATION_CDF_HELPER_H