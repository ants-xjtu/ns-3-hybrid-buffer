#ifndef HYBRID_BUFFER_STAR_SIMULATION_HELPER_H
#define HYBRID_BUFFER_STAR_SIMULATION_HELPER_H

#include "star-sim-base.h"

namespace ns3
{

namespace hb
{

class StarSimHelper : public StarSimBase
{
  public:
    StarSimHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelper() override;

    void Finish() override;

    void ConfigTraffic() override
    {
        ConfigTraffic(10 << 20);
    }

    void ConfigTraffic(uint64_t flowSize);
    void CreateTraffic() override;

    void SetupRouterPacketFilter();
    void SetupRouterPacketFilterCS7();
    void SetupRouterPacketFilterBE();
    void SetupRouterPacketFilter8COS();
    
    // Flow info
    struct FlowInfo
    {
        uint32_t srcId; //!< source id
        uint32_t dstId; //!< destination id
        Time startTime; //!< flow start time
        Time stopTime;  //!< flow stop time
        DataRate rate;  //!< sending rate
        uint64_t size;  //!< flow size in bytes
        std::string onTime;  //!< udp onoff on time
        std::string offTime; //!< udp onoff off time
        uint32_t pktSize;    //!< size of packet
        void Print(std::ostream& os) const;
    };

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

    void TraceFlows() override;
  private:
    void SetupDefaultTraffic();

  protected:
    // Traffic
    uint64_t m_flowSize;
    std::vector<ApplicationContainer> m_sourceApps;
    std::vector<ApplicationContainer> m_sinkApps;
    std::vector<FlowInfo> m_flows;
    FlowMonitorHelper m_flowMonitorHelper;
};

inline std::ostream&
operator<<(std::ostream& os, const FlowInfo& flow)
{
    flow.Print(os);
    return os;
}

} // namespace hb

} // namespace ns3

#endif
