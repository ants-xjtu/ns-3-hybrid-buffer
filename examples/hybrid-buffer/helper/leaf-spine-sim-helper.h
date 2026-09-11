#ifndef HYBRID_BUFFER_LEAF_SPINE_SIMULATION_HELPER_H
#define HYBRID_BUFFER_LEAF_SPINE_SIMULATION_HELPER_H

#include "../applications/ai-workload-helper.h"

#include "multi-node-base.h"
#include "cdf.h"

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <algorithm>
#include <vector>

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
    void ConfigRdmaTraffic(const std::string& rdmaFlowFile);
    void SetRdmaInitialRate(const DataRate& initialRate);
    void SetRdmaRto(Time rto);
    Time GetRdmaRto() const;
    void SetRdmaDataTrafficClass(uint32_t trafficClass);
    void SetRdmaWindow(uint32_t windowBytes);
    void SetAiWorkloadJctOutputFile(const std::string& path);
    void SetAiWorkloadConfig(const AiWorkloadConfig& config);
    void SetAiWorkloadScenario(const AiWorkloadScenario& scenario);
    void CreateTraffic() override;

    void CreateNormalTraffic();
    void CreateNormalCDFTraffic();
    void CreateBurstCDFTraffic();
    void CreateRdmaTraffic();
    void TraceRdmaFlowCompletion(Ptr<RdmaQueuePair> qp);

    void SetupSwitch() override;
    
    void SetupHostQueueDisc() override;
    void SetupRouterQueueDisc() override;
    void SetHostQueueDiscBytes(uint64_t size);
    uint64_t GetHostQueueDiscBytes() const;
    
    // void TraceSocket() override;
    void TraceTrafficManager() override;
    void TraceOffChipBuffer() override;
    void TraceOnChipBuffer() override;
    void TracePort() override;
   
    void Finish() override;
    void SetEnableSwitchSummary(bool enable);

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
    
    void SetupRouterPacketFilter8COS();
    void SetupRouterPacketFilterDefault();

    void SetSpineConfig(TrafficManagerConfig& routerConfig);

    const TrafficManagerConfig& GetSpineConfig() const;

    void SetNPortSpine(uint32_t nPort);

    uint32_t GetNPortSpine() const;

    void SetNPrioritySpine(uint32_t nPriority);

    uint32_t GetNPrioritySpine() const;

    void SetSramBufferSizeSpine(uint64_t sramBufferSize);

    uint64_t GetSramBufferSizeSpine() const;

    void SetSramBufferNumSpine(uint64_t sramBufferNum);

    uint64_t GetSramBufferNumSpine() const;

    void SetDramBufferSizeSpine(uint64_t dramBufferSize);

    uint64_t GetDramBufferSizeSpine() const;

    void SetDramBufferNumSpine(uint64_t dramBufferNum);

    uint64_t GetDramBufferNumSpine() const;

    void SetWriteBufferSizeSpine(uint64_t writeBufferSize);

    uint64_t GetWriteBufferSizeSpine() const;

    void SetWriteBufferNumSpine(uint64_t writeBufferNum);

    uint64_t GetWriteBufferNumSpine() const;

    void SetDramAtomicOpsizeSpine(uint32_t dramAtomicOpsize);

    uint32_t GetDramAtomicOpsizeSpine() const;

    void SetNDramChannelSpine(uint32_t nDramChannel);

    uint32_t GetNDramChannelSpine() const;

    void SetDramConfigPathSpine(std::string& configPath);

    const std::string& GetDramConfigPathSpine() const;

    void SetPrefetchBufferSizeSpine(QueueSize size);

    QueueSize GetPrefetchBufferSizeSpine() const;

    void SetSpineEgressBufferSize(uint64_t sizeBytes);

    void SetSpineVoqMaxQueueSize(uint64_t sizeBytes);

    void SetAdmissionPolicySpine(TrafficManagerConfig::AdmissionPolicy policy);

    TrafficManagerConfig::AdmissionPolicy GetAdmissionPolicySpine() const;

    void SetEvictionPolicySpine(TrafficManagerConfig::BufferManagerPolicy policy);

    TrafficManagerConfig::BufferManagerPolicy GetEvictionPolicySpine() const;

    void SetLeafConfig(TrafficManagerConfig& routerConfig);

    const TrafficManagerConfig& GetLeafConfig() const;

    void SetNPortLeaf(uint32_t nPort);

    uint32_t GetNPortLeaf() const;

    void SetNPriorityLeaf(uint32_t nPriority);

    uint32_t GetNPriorityLeaf() const;

    void SetSramBufferSizeLeaf(uint64_t sramBufferSize);

    uint64_t GetSramBufferSizeLeaf() const;

    void SetSramBufferNumLeaf(uint64_t sramBufferNum);

    uint64_t GetSramBufferNumLeaf() const;

    void SetDramBufferSizeLeaf(uint64_t dramBufferSize);

    uint64_t GetDramBufferSizeLeaf() const;

    void SetDramBufferNumLeaf(uint64_t dramBufferNum);

    uint64_t GetDramBufferNumLeaf() const;

    void SetWriteBufferSizeLeaf(uint64_t writeBufferSize);

    uint64_t GetWriteBufferSizeLeaf() const;

    void SetWriteBufferNumLeaf(uint64_t writeBufferNum);

    uint64_t GetWriteBufferNumLeaf() const;

    void SetDramAtomicOpsizeLeaf(uint32_t dramAtomicOpsize);

    uint32_t GetDramAtomicOpsizeLeaf() const;

    void SetNDramChannelLeaf(uint32_t nDramChannel);

    uint32_t GetNDramChannelLeaf() const;

    void SetDramConfigPathLeaf(std::string& configPath);

    const std::string& GetDramConfigPathLeaf() const;

    void SetPrefetchBufferSizeLeaf(QueueSize size);

    QueueSize GetPrefetchBufferSizeLeaf() const;

    void SetLeafDownlinkEgressBufferSize(uint64_t sizeBytes);

    void SetLeafUplinkEgressBufferSize(uint64_t sizeBytes);

    void SetLeafDownlinkVoqMaxQueueSize(uint64_t sizeBytes);

    void SetLeafUplinkVoqMaxQueueSize(uint64_t sizeBytes);

    void SetAdmissionPolicyLeaf(TrafficManagerConfig::AdmissionPolicy policy);

    TrafficManagerConfig::AdmissionPolicy GetAdmissionPolicyLeaf() const;

    void SetEvictionPolicyLeaf(TrafficManagerConfig::BufferManagerPolicy policy);

    TrafficManagerConfig::BufferManagerPolicy GetEvictionPolicyLeaf() const;

  protected:
    bool m_enableSwitchSummary = false;
    Ptr<OutputStreamWrapper> m_switchSummaryStream;

    struct RdmaFlowSpec
    {
        uint32_t srcServerId;
        uint32_t dstServerId;
        uint64_t sizeBytes;
        uint64_t startTimeNs;
    };

    void LoadRdmaFlowsFromCsv(const std::string& path);
    uint32_t GetSafeDefaultRdmaWindow() const;
    void InstallRdmaHostStack();
    void PopulateRdmaRoutingTables();
    void EnsureRdmaFctTracing();
    int32_t ResolveEcmpSpineForFlow(uint32_t srcServerId,
                                    uint32_t dstServerId,
                                    uint16_t sport,
                                    uint16_t dport,
                                    uint16_t pg);
    uint64_t ResolveSpinePortEgressBufferSizeBytes(uint32_t portId) const;
    uint64_t ResolveLeafPortEgressBufferSizeBytes(uint32_t portId) const;
    uint64_t ResolveSpinePortVoqMaxQueueSizeBytes(uint32_t portId) const;
    uint64_t ResolveLeafPortVoqMaxQueueSizeBytes(uint32_t portId) const;
    QueueSize ResolveSpinePortQueueSize(uint32_t portId) const;
    QueueSize ResolveLeafPortQueueSize(uint32_t portId) const;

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

    TrafficManagerConfig m_leafConfig; // leaf config
    TrafficManagerConfig m_spineConfig; // spine config
    QueueSize m_leafPrefetchBufferSize;
    QueueSize m_spinePrefetchBufferSize;
    uint64_t m_leafDownlinkEgressBufferSizeBytes;
    uint64_t m_leafUplinkEgressBufferSizeBytes;
    uint64_t m_spineEgressBufferSizeBytes;
    uint64_t m_leafDownlinkVoqMaxQueueSizeBytes;
    uint64_t m_leafUplinkVoqMaxQueueSizeBytes;
    uint64_t m_spineVoqMaxQueueSizeBytes;
    uint64_t m_hostQueueDiscBytes;

    // Traffic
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

    bool m_enableRdmaTraffic;
    bool m_enableAiWorkload;
    std::string m_rdmaFlowFile;
    std::vector<RdmaFlowSpec> m_rdmaFlows;
    uint16_t m_rdmaDefaultPg;
    uint32_t m_rdmaDataTrafficClass;
    Time m_rdmaDefaultBaseRtt;
    Time m_rdmaDefaultStopTime;
    DataRate m_rdmaInitialRate;
    Time m_rdmaRto;
    uint32_t m_rdmaWindow;
    uint16_t m_rdmaNextPort;
    Ptr<OutputStreamWrapper> m_rdmaFctTraceStream;
    std::vector<bool> m_rdmaFctTraceConnected;
    std::vector<bool> m_aiWorkloadTraceConnected;
    AiWorkloadHelper m_aiWorkloadHelper;

    ObjectFactory m_spineQdiscFactory;
    ObjectFactory m_leafQdiscFactory;
};

} // namespace hb

} // namespace ns3

#endif
