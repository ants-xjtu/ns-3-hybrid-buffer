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

class StarSimCDFSymmetricHelper : public StarSimBase
{
  public:
    StarSimCDFSymmetricHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimCDFSymmetricHelper() override;

    void ConfigTraffic() override;
    void ConfigNormalTraffic(double load, std::string flowSizeCdfFile, Time duration);
    void ConfigBurstTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders);
    void CreateTraffic() override;
    void CreateNormalTraffic();
    void CreateNormalCDFTraffic();
    void CreateBurstCDFTraffic();

    double GetFlowArrivalRate(CdfDistribution flowSizeCdf, double load) 
    {
        double flowRate = load * m_sendLinkCapacity.GetBitRate();
        flowRate = flowRate / (flowSizeCdf.GetMean() * 8.0);
        return flowRate;    
    }

    void AddFlow(FlowInfo flow)
    {
        m_flows.push_back(flow);
    }
 
    virtual void AddFlow(uint32_t srcId,
                         uint32_t dstId,
                         Time start,
                         Time stop,
                         DataRate rate = 0,
                         uint64_t flowSize = 0,
                         std::string onTime = "ns3::ConstantRandomVariable[Constant=1000]",
                         std::string offTime = "ns3::ConstantRandomVariable[Constant=0]",
                         uint32_t pktSize = 0)
    {
        if (rate == 0)
        {
            rate = m_sendLinkCapacity;
        }
        
        FlowInfo flow = {
                         .srcId = srcId,
                         .dstId = dstId,
                         .startTime = start,
                         .stopTime = stop,
                         .rate = rate,
                         .size = flowSize,
                         .onTime = onTime,
                         .offTime = offTime,
                         .pktSize = pktSize
                        };
        AddFlow(flow);
    }

    void SetupRouterPacketFilter() override;
    
    void SetupRouterPacketFilterCS7();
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

#endif
