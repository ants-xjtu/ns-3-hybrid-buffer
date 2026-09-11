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

#include <cstdint>
#include <iostream>
#include <map>
#include <utility>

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
    static inline const uint32_t DEFAULT_MTU_BYTES = 1500;
    // Length of ip header
    static inline const uint32_t DEFAULT_IPHDR_BYTES = 20;
    // Length of tcp header, including 12 bytes of options
    static inline const uint32_t DEFAULT_TCPHDR_BYTES = 20 + 12;
    // Length of udp header
    static inline const uint32_t UDPHDR_BYTES = 8;
    // length of ip payload
    static inline const uint32_t DEFAULT_IPPAYLOAD_BYTES = DEFAULT_MTU_BYTES - DEFAULT_IPHDR_BYTES;
    // Length of tcp payload
    static inline const uint32_t DEFAULT_TCPPAYLOAD_BYTES = DEFAULT_IPPAYLOAD_BYTES - DEFAULT_TCPHDR_BYTES;
    // Length of udp payload
    static inline const uint32_t DEFAULT_UDPPAYLOAD_BYTES = DEFAULT_IPPAYLOAD_BYTES - UDPHDR_BYTES;

    // Convert applicate-layer traffic rate to physical-layer traffic rate
    DataRate ConvertPhyRateToAppRate(DataRate phyRate, std::string socketType);
    DataRate ConvertPhyRateToAppRate(DataRate phyRate);
 
    // Get the payload size of a packet
    // Payload size = MTU - header length
    uint32_t GetPayloadSize(std::string socketType)
    {
        if (socketType == "tcp")
        {
            return m_mtu_bytes - m_ip_header_bytes - m_tcp_header_bytes;
        }
        else if (socketType == "udp")
        {
            return m_mtu_bytes - m_ip_header_bytes - UDPHDR_BYTES;
        }
        else
        {
            return m_mtu_bytes - m_ip_header_bytes;
        }
    }

    virtual void Initialize();

    virtual void ConfigTopology() = 0;
    // NOTE: transport configuration should be run AFTER topology configuration
    virtual void ConfigTransport(std::string socketType = "udp",
                                 std::string ccType = "ns3::TcpNewReno");

    virtual void ConfigRoute()
    {
        // Config::SetDefault("ns3::Ipv4GlobalRouting::RandomEcmpRouting", BooleanValue(true));
        Config::SetDefault("ns3::Ipv4GlobalRouting::FlowEcmpRouting", BooleanValue(true));
    }

    void SetMTU(uint32_t byte);
    void SetTCPHeaderBytes(uint32_t byte);
    void SetIPHeaderBytes(uint32_t byte);
    void SetEnableFlowMonitor(bool enable);
    void SetEnableDropTracing(bool enable);
    void SetOutputDir(const std::string& path);
    void SetProgressInterval(Time interval);

    virtual void ConfigTraffic() = 0;
    virtual void CreateTopology() = 0;
    virtual void SetupSwitch() = 0;
    // virtual void SetupConfig(const std::string& config_path) = 0;
    virtual void SetupHostQueueDisc() = 0;
    virtual void SetupRouterQueueDisc() = 0;
    virtual void SetupRouterPacketFilter() = 0;
    virtual void PopulateRoutingTables();
    virtual void CreateTraffic() = 0;
    virtual void AttachMemorySystem() = 0;

    virtual void SetupTracing();

    virtual void SetupSimulator() = 0;
  
    // virtual void TraceSocket() = 0;
    virtual void TraceTrafficManager() = 0;
    virtual void TraceOffChipBuffer() = 0;
    virtual void TraceOnChipBuffer() = 0;
    virtual void TracePort() = 0;
    virtual void TraceFlows();
    virtual void TraceDrops();

    virtual Time GetRtt() = 0;
    virtual uint64_t GetBdp() = 0;

    virtual uint32_t GetMaxCwnd()
    {
        return 10 * GetBdp();
    }
 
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
                         DataRate rate,
                         uint64_t flowSize = 0,
                         std::string onTime = "ns3::ConstantRandomVariable[Constant=1000]",
                         std::string offTime = "ns3::ConstantRandomVariable[Constant=0]",
                         uint32_t pktSize = 0)
    {   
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
    uint32_t m_mtu_bytes;
    uint32_t m_ip_header_bytes;
    uint32_t m_tcp_header_bytes;

    Time m_startTime;
    Time m_stopTime;

    std::string m_socketType;
    std::string m_ccType;
    std::string m_simName; 
    std::string m_outputDir;

    // General Traffic
    uint64_t m_flowSize;
    std::vector<ApplicationContainer> m_sourceApps;
    std::vector<ApplicationContainer> m_sinkApps;
    std::vector<FlowInfo> m_flows;
    bool m_enableFlowMonitor;
    bool m_enableDropTracing = true;
    Time m_progressInterval;
    FlowMonitorHelper m_flowMonitorHelper;
    Ptr<OutputStreamWrapper> m_dropEventTraceStream;
    std::map<std::pair<std::string, std::string>, std::pair<uint64_t, uint64_t>> m_dropStats;

    std::string ResolveOutputPath(const std::string& filename) const;
    void RecordDropEvent(const std::string& source,
                         const std::string& context,
                         uint64_t bytes,
                         uint64_t uid,
                         const std::string& extra = "");
    void WriteDropSummary();
    void TraceMacTxDrop(std::string context, Ptr<const Packet> packet);
    void TraceMacRxDrop(std::string context, Ptr<const Packet> packet);
    void TracePhyTxDrop(std::string context, Ptr<const Packet> packet);
    void TracePhyRxDrop(std::string context, Ptr<const Packet> packet);
    void TraceQbbDrop(std::string context, Ptr<const Packet> packet, uint32_t queueIndex);
    void TraceQueueDiscDrop(std::string context, Ptr<const QueueDiscItem> item);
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
    std::cout << "[progress] sim time: " << Simulator::Now().GetMicroSeconds() << " us"
              << std::endl;
    Simulator::Schedule(interval, &PrintProgress, interval);
}

} // namespace ns3

#endif
