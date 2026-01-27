#ifndef HYBRID_BUFFER_LEAF_SPINE_SIMULATION_HELPER_H
#define HYBRID_BUFFER_LEAF_SPINE_SIMULATION_HELPER_H

#include "multi-node-base.h"
#include "cdf.h"

#include "ns3/core-module.h"

#include <algorithm>

namespace ns3
{

namespace hb
{

class LeafSpineSimHelper : public MultiNodeBase
{
  public:
    LeafSpineSimHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));

    ~LeafSpineSimHelper() override;

    void ConfigTopology() override;
    void ConfigTopology(uint32_t nSpines, 
                        uint32_t nLeafs, 
                        uint32_t nSeversPerLeaf, 
                        DataRate coreLinkCapacity,
                        DataRate edgeLinkCapacity,
                        Time coreLinkDelay,
                        Time edgeLinkDelay);

    void CreateTopology() override; 
    
    void ConfigTraffic() override;
    void ConfigNormalCDFTraffic(double load, std::string flowSizeCdfFile, Time duration);
    void ConfigBurstCDFTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders);
    void CreateTraffic() override;

    void CreateNormalTraffic();
    void CreateNormalCDFTraffic();
    void CreateBurstCDFTraffic();

    void SetupSwitch() override;
    
    void SetupHostQueueDisc() override;
    void SetupRouterQueueDisc() override;
    
    // void TraceSocket() override;
    void TraceMmu() override;
    void TraceOffChipBuffer() override;
    void TraceOnChipBuffer() override;
    void TracePort() override;
   
    void Finish() override;

    void AttachMemorySystem() override;    
 
    Time GetIntraRackRtt()
    {
        return 4 * m_edgeLinkDelay;
    }

    Time GetInterRackRtt()
    {
        return 4 * (m_edgeLinkDelay + m_coreLinkDelay);
    }
    
    Time GetRtt() override
    {
        return GetInterRackRtt();
    }

    uint64_t GetBdp() override
    {
        DataRate bottRate = std::min(m_edgeLinkCapacity, m_coreLinkCapacity);
        return static_cast<uint64_t>(bottRate * GetRtt() / 8);
    }

    double GetOversubscriptionRatio()
    {
        double ratio = m_coreLinkCapacity.GetBitRate() * m_nSpines;
        return m_edgeLinkCapacity.GetBitRate() * m_nServersPerLeaf / ratio;
    }

    double GetFlowArrivalRate(CdfDistribution flowSizeCdf, double load) 
    {
        double flowRate = load * m_edgeLinkCapacity.GetBitRate();
        flowRate = flowRate / GetOversubscriptionRatio();
        flowRate = flowRate / (flowSizeCdf.GetMean() * 8.0);
        return flowRate;    
    }

    uint32_t GetServerCount()
    {
        return m_nLeaves * m_nServersPerLeaf;
    }

    uint32_t GetSpineCount()
    {
        return m_nSpines;
    }

    uint32_t GetLeafCount()
    {
        return m_nLeaves;
    }

    void SetupRouterPacketFilter() override;
    
    void SetupRouterPacketFilterCS7();
  protected:
    // Topology
    uint32_t m_nSpines;
    uint32_t m_nLeaves;
    uint32_t m_nServersPerLeaf;
    DataRate m_edgeLinkCapacity;
    DataRate m_coreLinkCapacity;
    Time m_edgeLinkDelay;
    Time m_coreLinkDelay;

    std::vector<NetDeviceContainer> m_spineDevices;  //!< Net Device container for each spine switch
    std::vector<NetDeviceContainer> m_leafDevices;   //!< Net Device container for each leaf switch
    std::vector<NetDeviceContainer> m_serverDevices; //!< Net Device container for each server
    
    NodeContainer m_spines;                   //!< Node container for all spine switches
    NodeContainer m_leaves;                    //!< Node container for all leaf switches
    NodeContainer m_servers;                         //!< Node container for all servers
    
    std::vector<Ipv4InterfaceContainer> m_spineInterfaces; //!< IPv4 interfaces of each spine switch
    std::vector<Ipv4InterfaceContainer> m_leafInterfaces;  //!< IPv4 interfaces of each leaf switch
    std::vector<Ipv4InterfaceContainer> m_serverInterfaces; //!< IPv4 interfaces of each server

    SwitchMmu::RouterConfig m_leafConfig; // leaf config
    SwitchMmu::RouterConfig m_routerConfig; // spine config

    // Trafic   
    double m_normalLoad;
    double m_burstLoad;
    
    std::string m_flowSizeNormalCdfFile;
    std::string m_flowSizeBurstCdfFile;

    Time m_normalTrafficDuration;
    Time m_burstTrafficDuration;
    Time m_cdfStartTime;

    uint32_t m_cdfBurstSender;

    CdfDistribution m_normalFlowSizeCdf;
    CdfDistribution m_burstFlowSizeCdf;
    Ptr<EmpiricalRandomVariable> m_rvNormalFlowSizeCdf;
    Ptr<ExponentialRandomVariable> m_rvNormalFlowInterval;
    Ptr<EmpiricalRandomVariable> m_rvBurstFlowSizeCdf;
    Ptr<ExponentialRandomVariable> m_rvBurstFlowInterval;

    ObjectFactory m_routerFifoQdiscFactory;
};

} // namespace hb

} // namespace ns3

#endif
