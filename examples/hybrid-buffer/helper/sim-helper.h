#ifndef HYBRID_BUFFER_SIMULATION_HELPER_H
#define HYBRID_BUFFER_SIMULATION_HELPER_H

#include "ns3/applications-module.h"
#include "ns3/attribute-construction-list.h"
#include "ns3/core-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-layout-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <iostream>

namespace ns3
{

namespace hb
{

class SimHelper : public Object
{
  public:
    SimHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));

    virtual ~SimHelper();

    void Run();
    // Setup all
    void Setup();
    // Post actions after simulation is done
    virtual void Finish();

    // MTU size in bytes
    static const uint32_t MTU_BYTES = 1500;
    // Length of ppp header
    static const uint32_t PPPHDR_BYTES = 2;
    // Length of ip header
    static const uint32_t IPHDR_BYTES = 20;
    // Length of tcp header, including 12 bytes of options
    static const uint32_t TCPHDR_BYTES = 20 + 12;
    // Length of udp header
    static const uint32_t UDPHDR_BYTES = 8;
    // length of ip payload
    static const uint32_t IPPAYLOAD_BYTES = MTU_BYTES - IPHDR_BYTES - PPPHDR_BYTES;
    // Length of tcp payload
    static const uint32_t TCPPAYLOAD_BYTES = IPPAYLOAD_BYTES - TCPHDR_BYTES;
    // Length of udp payload
    static const uint32_t UDPPAYLOAD_BYTES = IPPAYLOAD_BYTES - UDPHDR_BYTES;

    // Convert applicate-layer traffic rate to physical-layer traffic rate
    static DataRate ConvertPhyRateToAppRate(DataRate phyRate, std::string socketType);

    DataRate ConvertPhyRateToAppRate(DataRate phyRate);
 
    // Get the payload size of a packet
    // Payload size = MTU - header length
    uint32_t GetPayloadSize()
    {
        if (m_socketType == "tcp")
        {
            return TCPPAYLOAD_BYTES;
        }
        else if (m_socketType == "udp")
        {
            return UDPPAYLOAD_BYTES;
        }
        else
        {
            return MTU_BYTES - IPHDR_BYTES;
        }
    }

    virtual void Initialize();

    virtual void ConfigTopology() = 0;
    // NOTE: transport configuration should be run AFTER topology configuration
    virtual void ConfigTransport(std::string socketType = "udp",
                                 std::string ccType = "ns3::TcpNewReno");

    virtual void ConfigRoute()
    {
        Config::SetDefault("ns3::Ipv4GlobalRouting::RandomEcmpRouting", BooleanValue(true));
    }

    virtual void ConfigTraffic() = 0;
    virtual void CreateTopology() = 0;
    virtual void SetupSwitch() = 0;
    virtual void SetupConfig(const std::string& config_path) = 0;
    virtual void SetupHostQueueDisc() = 0;
    virtual void SetupRouterQueueDisc() = 0;
    virtual void SetupRouterPacketFilter() = 0;
    virtual void PopulateRoutingTables();
    virtual void CreateTraffic() = 0;
    virtual void AttachMemorySystem() = 0;

    virtual void SetupTracing();

    virtual void SetupSimulator() = 0;
  
    virtual void TraceSocket() = 0;
    virtual void TraceMmu() = 0;
    virtual void TraceOffChipBuffer() = 0;
    virtual void TraceFlows();

    virtual Time GetRtt() = 0;
    virtual uint64_t GetBdp() = 0;

    virtual uint32_t GetMaxCwnd()
    {
        return 10 * GetBdp();
    }

    void SetReorderQueueSize(QueueSize queueSize);
 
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
        // if (rate == 0)
        // {
        //      rate = m_sendLinkCapacity;
        // }
        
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

  protected:
    Time m_startTime;
    Time m_stopTime;
    
    std::string m_socketType;
    std::string m_ccType;
    std::string m_simName; 
    
    QueueSize m_reorderQueueSize;
    
    std::string m_configPath;

    // General Traffic
    uint64_t m_flowSize;
    std::vector<ApplicationContainer> m_sourceApps;
    std::vector<ApplicationContainer> m_sinkApps;
    std::vector<FlowInfo> m_flows;
    FlowMonitorHelper m_flowMonitorHelper;
};

inline std::ostream&
operator<<(std::ostream& os, const SimHelper::FlowInfo& flow)
{
    flow.Print(os);
    return os;
}

} // namespace hb

inline void
PrintProgress(Time interval)
{
    std::cout << Simulator::Now().GetSeconds() << "s" << std::endl;
    Simulator::Schedule(interval, &PrintProgress, interval);
}

} // namespace ns3

#endif
