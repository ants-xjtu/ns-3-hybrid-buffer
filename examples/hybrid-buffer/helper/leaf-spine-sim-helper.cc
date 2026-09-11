#include "leaf-spine-sim-helper.h"

#include "../applications/ai-workload-tracker.h"

#include "ns3/internet-stack-helper.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-header.h"
#include "ns3/ipv4-route.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ppp-header.h"
#include "ns3/qbb-helper.h"
#include "ns3/qbb-point-to-point-helper.h"
#include "ns3/rdma-client-helper.h"
#include "ns3/rdma-driver.h"
#include "ns3/rdma-header.h"
#include "ns3/rdma-hw.h"
#include "ns3/socket.h"
#include "ns3/udp-header.h"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("LeafSpineSimHelper");

namespace
{

using PortTxTraceFn = void (*)(uint64_t*, Ptr<const Packet>);
using VoqUsageTraceFn = void (*)(std::vector<Ptr<OutputStreamWrapper>>, uint32_t, Ptr<const Node>);
constexpr uint8_t RDMA_ACK_PROTOCOL = 0xFC;
constexpr uint8_t RDMA_NACK_PROTOCOL = 0xFD;
constexpr uint32_t LEAF_SPINE_RDMA_PAYLOAD_BYTES = 4000;

QueueSize
MakeByteQueueSize(uint64_t sizeBytes)
{
    return QueueSize(QueueSizeUnit::BYTES, sizeBytes);
}

uint32_t
GetLeafSpineRdmaMtuBytes()
{
    RdmaHeader rdmaHeader;
    UdpHeader udpHeader;
    Ipv4Header ipHeader;
    PppHeader pppHeader;
    return LEAF_SPINE_RDMA_PAYLOAD_BYTES + rdmaHeader.GetSerializedSize() +
           udpHeader.GetSerializedSize() + ipHeader.GetSerializedSize() +
           pppHeader.GetSerializedSize();
}

} // namespace

LeafSpineSimHelper::LeafSpineSimHelper(std::string simName, Time start, Time stop)
    : MultiNodeBase(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_spineQdiscFactory.SetTypeId("ns3::OutputQueueDisc");
    m_leafQdiscFactory.SetTypeId("ns3::OutputQueueDisc");

    m_enableHbmThroughputTracing = false;
    m_enableWBufferThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enablePortThroughputTracing = false;

    m_enableSramBufferUsageTracing = false;
    m_enableWriteBufferUsageTracing = false;
    m_enableDramBufferUsageTracing = false;
    m_enableGlobalStatsTracing = false;
    m_enableVOQUsageTracing = false;

    m_rvNormalFlowInterval = nullptr;
    m_rvNormalFlowSizeCdf = nullptr;
    m_rvBurstFlowSizeCdf = nullptr;
    m_rvBurstFlowInterval = nullptr;

    m_normalLoad = 0;
    m_burstLoad = 0;

    m_enableRdmaTraffic = false;
    m_enableAiWorkload = false;
    m_rdmaFlowFile.clear();
    m_rdmaFlows.clear();
    m_rdmaDefaultPg = 0;
    m_rdmaDataTrafficClass = 7;
    m_rdmaDefaultBaseRtt = TimeStep(0);
    m_rdmaDefaultStopTime = TimeStep(0);
    m_rdmaInitialRate = DataRate("0bps");
    m_rdmaRto = MicroSeconds(40000);
    m_rdmaWindow = 0;
    m_rdmaNextPort = 20000;
    m_rdmaFctTraceStream = nullptr;
    m_spinePrefetchBufferSize = QueueSize("128p");
    m_leafPrefetchBufferSize = QueueSize("128p");
    m_leafDownlinkEgressBufferSizeBytes = 0;
    m_leafUplinkEgressBufferSizeBytes = 0;
    m_spineEgressBufferSizeBytes = 0;
    m_leafDownlinkVoqMaxQueueSizeBytes = 0;
    m_leafUplinkVoqMaxQueueSizeBytes = 0;
    m_spineVoqMaxQueueSizeBytes = 0;
    m_hostQueueDiscBytes = 1500 << 10;

    Initialize();
}

LeafSpineSimHelper::~LeafSpineSimHelper()
{
    NS_LOG_FUNCTION(this);
}

void
LeafSpineSimHelper::Finish()
{
    NS_LOG_FUNCTION(this);
    SimHelper::Finish();
    if (!m_enableSwitchSummary || m_switchSummaryStream == nullptr)
    {
        return;
    }

    auto& output = *m_switchSummaryStream->GetStream();
    output << std::setprecision(17);
    const auto writeSwitches = [&output](const NodeContainer& nodes, const char* role) {
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            const auto& stats = nodes.Get(i)->GetObject<TrafficManager>()->GetStats();
            output << role << ',' << i << ',' << stats.nTotalArrivedPackets << ','
                   << stats.nTotalArrivedBytes << ',' << stats.nTotalDroppedPackets << ','
                   << stats.nTotalDroppedBytes << ',';
            if (stats.nTotalArrivedPackets != 0)
            {
                output << static_cast<double>(stats.nTotalDroppedPackets) /
                              stats.nTotalArrivedPackets;
            }
            output << ',' << stats.nTotalSramDroppedPackets << ',' << stats.nTotalDramDroppedPackets
                   << ',' << stats.nTotalAqmDroppedPackets << '\n';
        }
    };
    writeSwitches(m_spines, "spine");
    writeSwitches(m_leaves, "leaf");
    output.flush();
    m_switchSummaryStream = nullptr;
}

void
LeafSpineSimHelper::SetEnableSwitchSummary(bool enable)
{
    m_enableSwitchSummary = enable;
}

void
LeafSpineSimHelper::TraceRdmaFlowCompletion(Ptr<RdmaQueuePair> qp)
{
    NS_LOG_FUNCTION(this << qp);

    if (m_rdmaFctTraceStream == nullptr || qp == nullptr)
    {
        return;
    }

    const uint64_t completionNs = Simulator::Now().GetNanoSeconds();
    const uint64_t startNs = qp->startTime.GetNanoSeconds();
    const uint64_t fctNs = completionNs >= startNs ? completionNs - startNs : 0;

    *m_rdmaFctTraceStream->GetStream() << completionNs << "," << startNs << ","
                                      << qp->sip << "," << qp->dip << "," << qp->sport << ","
                                      << qp->dport << "," << qp->m_pg << "," << qp->m_size
                                      << "," << fctNs << std::endl;
}

void 
LeafSpineSimHelper::SetSpineConfig(TrafficManagerConfig& routerConfig)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig = routerConfig;
}

const TrafficManagerConfig& 
LeafSpineSimHelper::GetSpineConfig() const
{
    return m_spineConfig;
}

void 
LeafSpineSimHelper::SetNPortSpine(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.nPort = nPort;
}

uint32_t 
LeafSpineSimHelper::GetNPortSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.nPort;
}

void 
LeafSpineSimHelper::SetNPrioritySpine(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.nTrafficClass = nPriority;
}

uint32_t 
LeafSpineSimHelper::GetNPrioritySpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.nTrafficClass;
}

void 
LeafSpineSimHelper::SetSramBufferSizeSpine(uint64_t sramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.sramBufferSize = sramBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetSramBufferSizeSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.sramBufferSize;
}

void 
LeafSpineSimHelper::SetSramBufferNumSpine(uint64_t sramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.sramBufferNum = sramBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetSramBufferNumSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.sramBufferNum;
}

void 
LeafSpineSimHelper::SetDramBufferSizeSpine(uint64_t dramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.dramBufferSize = dramBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetDramBufferSizeSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.dramBufferSize;
}

void 
LeafSpineSimHelper::SetDramBufferNumSpine(uint64_t dramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.dramBufferNum = dramBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetDramBufferNumSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.dramBufferNum;
}

void 
LeafSpineSimHelper::SetWriteBufferSizeSpine(uint64_t writeBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.wcacheChunckSize = writeBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetWriteBufferSizeSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.wcacheChunckSize;
}

void 
LeafSpineSimHelper::SetWriteBufferNumSpine(uint64_t writeBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.wcacheChunckNum = writeBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetWriteBufferNumSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.wcacheChunckNum;
}

void 
LeafSpineSimHelper::SetDramAtomicOpsizeSpine(uint32_t dramAtomicOpsize)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.dramAtomicOpsize = dramAtomicOpsize;
}

uint32_t 
LeafSpineSimHelper::GetDramAtomicOpsizeSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.dramAtomicOpsize;
}

void 
LeafSpineSimHelper::SetNDramChannelSpine(uint32_t nDramChannel)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.dramChannelNum = nDramChannel;
}

uint32_t 
LeafSpineSimHelper::GetNDramChannelSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.dramChannelNum;
}

void 
LeafSpineSimHelper::SetDramConfigPathSpine(std::string& configPath)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.dramConfigPath = configPath;
}

const std::string& 
LeafSpineSimHelper::GetDramConfigPathSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.dramConfigPath;
}

void 
LeafSpineSimHelper::SetPrefetchBufferSizeSpine(QueueSize size)
{
    NS_LOG_FUNCTION(this);
    m_spinePrefetchBufferSize = size;
}

QueueSize 
LeafSpineSimHelper::GetPrefetchBufferSizeSpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spinePrefetchBufferSize;
}

void
LeafSpineSimHelper::SetSpineEgressBufferSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_spineEgressBufferSizeBytes = sizeBytes;
}

void
LeafSpineSimHelper::SetSpineVoqMaxQueueSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_spineVoqMaxQueueSizeBytes = sizeBytes;
}

void 
LeafSpineSimHelper::SetAdmissionPolicySpine(TrafficManagerConfig::AdmissionPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.admissionPolicy = policy;
}

TrafficManagerConfig::AdmissionPolicy 
LeafSpineSimHelper::GetAdmissionPolicySpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.admissionPolicy;
}

void 
LeafSpineSimHelper::SetEvictionPolicySpine(TrafficManagerConfig::BufferManagerPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_spineConfig.bmPolicy = policy;
}

TrafficManagerConfig::BufferManagerPolicy 
LeafSpineSimHelper::GetEvictionPolicySpine() const
{
    NS_LOG_FUNCTION(this);
    return m_spineConfig.bmPolicy;
}

void 
LeafSpineSimHelper::SetLeafConfig(TrafficManagerConfig& routerConfig)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig = routerConfig;
}

const TrafficManagerConfig& 
LeafSpineSimHelper::GetLeafConfig() const
{
    return m_leafConfig;
}

void 
LeafSpineSimHelper::SetNPortLeaf(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.nPort = nPort;
}

uint32_t 
LeafSpineSimHelper::GetNPortLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.nPort;
}

void 
LeafSpineSimHelper::SetNPriorityLeaf(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.nTrafficClass = nPriority;
}

uint32_t 
LeafSpineSimHelper::GetNPriorityLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.nTrafficClass;
}

void 
LeafSpineSimHelper::SetSramBufferSizeLeaf(uint64_t sramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.sramBufferSize = sramBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetSramBufferSizeLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.sramBufferSize;
}

void 
LeafSpineSimHelper::SetSramBufferNumLeaf(uint64_t sramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.sramBufferNum = sramBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetSramBufferNumLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.sramBufferNum;
}

void 
LeafSpineSimHelper::SetDramBufferSizeLeaf(uint64_t dramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.dramBufferSize = dramBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetDramBufferSizeLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.dramBufferSize;
}

void 
LeafSpineSimHelper::SetDramBufferNumLeaf(uint64_t dramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.dramBufferNum = dramBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetDramBufferNumLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.dramBufferNum;
}

void 
LeafSpineSimHelper::SetWriteBufferSizeLeaf(uint64_t writeBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.wcacheChunckSize = writeBufferSize;
}

uint64_t 
LeafSpineSimHelper::GetWriteBufferSizeLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.wcacheChunckSize;
}

void 
LeafSpineSimHelper::SetWriteBufferNumLeaf(uint64_t writeBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.wcacheChunckNum = writeBufferNum;
}

uint64_t 
LeafSpineSimHelper::GetWriteBufferNumLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.wcacheChunckNum;
}

void 
LeafSpineSimHelper::SetDramAtomicOpsizeLeaf(uint32_t dramAtomicOpsize)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.dramAtomicOpsize = dramAtomicOpsize;
}

uint32_t 
LeafSpineSimHelper::GetDramAtomicOpsizeLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.dramAtomicOpsize;
}

void 
LeafSpineSimHelper::SetNDramChannelLeaf(uint32_t nDramChannel)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.dramChannelNum = nDramChannel;
}

uint32_t 
LeafSpineSimHelper::GetNDramChannelLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.dramChannelNum;
}

void 
LeafSpineSimHelper::SetDramConfigPathLeaf(std::string& configPath)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.dramConfigPath = configPath;
}

const std::string& 
LeafSpineSimHelper::GetDramConfigPathLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.dramConfigPath;
}

void 
LeafSpineSimHelper::SetPrefetchBufferSizeLeaf(QueueSize size)
{
    NS_LOG_FUNCTION(this);
    m_leafPrefetchBufferSize = size;
}

QueueSize 
LeafSpineSimHelper::GetPrefetchBufferSizeLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafPrefetchBufferSize;
}

void
LeafSpineSimHelper::SetLeafDownlinkEgressBufferSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_leafDownlinkEgressBufferSizeBytes = sizeBytes;
}

void
LeafSpineSimHelper::SetLeafUplinkEgressBufferSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_leafUplinkEgressBufferSizeBytes = sizeBytes;
}

void
LeafSpineSimHelper::SetLeafDownlinkVoqMaxQueueSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_leafDownlinkVoqMaxQueueSizeBytes = sizeBytes;
}

void
LeafSpineSimHelper::SetLeafUplinkVoqMaxQueueSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_leafUplinkVoqMaxQueueSizeBytes = sizeBytes;
}

void 
LeafSpineSimHelper::SetAdmissionPolicyLeaf(TrafficManagerConfig::AdmissionPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.admissionPolicy = policy;
}

TrafficManagerConfig::AdmissionPolicy 
LeafSpineSimHelper::GetAdmissionPolicyLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.admissionPolicy;
}

void 
LeafSpineSimHelper::SetEvictionPolicyLeaf(TrafficManagerConfig::BufferManagerPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_leafConfig.bmPolicy = policy;
}

TrafficManagerConfig::BufferManagerPolicy 
LeafSpineSimHelper::GetEvictionPolicyLeaf() const
{
    NS_LOG_FUNCTION(this);
    return m_leafConfig.bmPolicy;
}

uint64_t
LeafSpineSimHelper::ResolveSpinePortEgressBufferSizeBytes(uint32_t portId) const
{
    NS_LOG_FUNCTION(this << portId);
    return m_spineEgressBufferSizeBytes;
}

uint64_t
LeafSpineSimHelper::ResolveLeafPortEgressBufferSizeBytes(uint32_t portId) const
{
    NS_LOG_FUNCTION(this << portId);
    if (portId < m_nServersPerLeaf)
    {
        return m_leafDownlinkEgressBufferSizeBytes;
    }
    return m_leafUplinkEgressBufferSizeBytes;
}

QueueSize
LeafSpineSimHelper::ResolveSpinePortQueueSize(uint32_t portId) const
{
    const uint64_t sizeBytes = ResolveSpinePortEgressBufferSizeBytes(portId);
    if (sizeBytes > 0)
    {
        return MakeByteQueueSize(sizeBytes);
    }
    return m_spinePrefetchBufferSize;
}

QueueSize
LeafSpineSimHelper::ResolveLeafPortQueueSize(uint32_t portId) const
{
    const uint64_t sizeBytes = ResolveLeafPortEgressBufferSizeBytes(portId);
    if (sizeBytes > 0)
    {
        return MakeByteQueueSize(sizeBytes);
    }
    return m_leafPrefetchBufferSize;
}

uint64_t
LeafSpineSimHelper::ResolveSpinePortVoqMaxQueueSizeBytes(uint32_t portId) const
{
    NS_LOG_FUNCTION(this << portId);
    return m_spineVoqMaxQueueSizeBytes;
}

uint64_t
LeafSpineSimHelper::ResolveLeafPortVoqMaxQueueSizeBytes(uint32_t portId) const
{
    NS_LOG_FUNCTION(this << portId);
    if (portId < m_nServersPerLeaf)
    {
        return m_leafDownlinkVoqMaxQueueSizeBytes;
    }
    return m_leafUplinkVoqMaxQueueSizeBytes;
}

void
LeafSpineSimHelper::AttachMemorySystem()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        Ptr<OffChipBuffer> offChipBuffer = m_spines.Get(i)->GetObject<OffChipBuffer>();
        if (offChipBuffer == nullptr)
        {
            continue;
        }
        Ptr<MemorySystem> memorySystem = offChipBuffer->GetMemorySystem();
        m_multiNodeSim->AddMemorySystem(memorySystem);
    }
    
    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        Ptr<OffChipBuffer> offChipBuffer = m_leaves.Get(i)->GetObject<OffChipBuffer>();
        if (offChipBuffer == nullptr)
        {
            continue;
        }
        Ptr<MemorySystem> memorySystem = offChipBuffer->GetMemorySystem();
        m_multiNodeSim->AddMemorySystem(memorySystem);
    }
}

void
LeafSpineSimHelper::SetRdmaInitialRate(const DataRate& initialRate)
{
    NS_LOG_FUNCTION(this << initialRate);
    m_rdmaInitialRate = initialRate;
}

void
LeafSpineSimHelper::SetRdmaRto(Time rto)
{
    NS_LOG_FUNCTION(this << rto);
    m_rdmaRto = rto;
}

Time
LeafSpineSimHelper::GetRdmaRto() const
{
    NS_LOG_FUNCTION(this);
    return m_rdmaRto;
}

void
LeafSpineSimHelper::SetRdmaDataTrafficClass(uint32_t trafficClass)
{
    NS_LOG_FUNCTION(this << trafficClass);
    m_rdmaDataTrafficClass = trafficClass;
}

void
LeafSpineSimHelper::SetRdmaWindow(uint32_t windowBytes)
{
    NS_LOG_FUNCTION(this << windowBytes);
    m_rdmaWindow = windowBytes;
}

void
LeafSpineSimHelper::SetAiWorkloadJctOutputFile(const std::string& path)
{
    NS_LOG_FUNCTION(this << path);
    m_aiWorkloadHelper.SetJctOutputFile(path);
}

void
LeafSpineSimHelper::InstallRdmaHostStack()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetServerCount(); ++i)
    {
        Ptr<Node> server = m_servers.Get(i);
        if (server->GetObject<RdmaDriver>() != nullptr)
        {
            continue;
        }

        bool hasQbbNic = false;
        for (uint32_t devIndex = 0; devIndex < server->GetNDevices(); ++devIndex)
        {
            if (DynamicCast<QbbNetDevice>(server->GetDevice(devIndex)) != nullptr)
            {
                hasQbbNic = true;
                break;
            }
        }
        NS_ABORT_MSG_IF(!hasQbbNic,
                        "LeafSpineSimHelper::InstallRdmaHostStack: server node "
                            << i << " has no QbbNetDevice");

        Ptr<RdmaHw> rdmaHw = CreateObject<RdmaHw>();
        rdmaHw->SetAttribute("Mtu", UintegerValue(GetLeafSpineRdmaMtuBytes()));
        rdmaHw->SetAttribute("L2AckInterval", UintegerValue(1));
        rdmaHw->SetAttribute("Rto", TimeValue(m_rdmaRto));
        if (m_rdmaInitialRate.GetBitRate() > 0)
        {
            rdmaHw->SetAttribute("InitialRate", DataRateValue(m_rdmaInitialRate));
        }
        Ptr<RdmaDriver> rdmaDriver = CreateObject<RdmaDriver>();
        rdmaDriver->SetNode(server);
        rdmaDriver->SetRdmaHw(rdmaHw);
        server->AggregateObject(rdmaHw);
        server->AggregateObject(rdmaDriver);
        rdmaDriver->Init();
    }
}

void
LeafSpineSimHelper::PopulateRdmaRoutingTables()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t srcServerId = 0; srcServerId < GetServerCount(); ++srcServerId)
    {
        Ptr<Node> srcNode = m_servers.Get(srcServerId);
        Ptr<RdmaHw> rdmaHw = srcNode->GetObject<RdmaHw>();
        if (rdmaHw == nullptr)
        {
            continue;
        }

        int32_t rdmaNicIndex = -1;
        for (uint32_t devIndex = 0; devIndex < srcNode->GetNDevices(); ++devIndex)
        {
            if (DynamicCast<QbbNetDevice>(srcNode->GetDevice(devIndex)) != nullptr)
            {
                rdmaNicIndex = static_cast<int32_t>(devIndex);
                break;
            }
        }

        NS_ABORT_MSG_IF(rdmaNicIndex < 0,
                        "LeafSpineSimHelper::PopulateRdmaRoutingTables: server node "
                            << srcServerId << " has no QbbNetDevice");

        rdmaHw->ClearTable();
        for (uint32_t dstServerId = 0; dstServerId < GetServerCount(); ++dstServerId)
        {
            if (dstServerId == srcServerId)
            {
                continue;
            }

            Ipv4Address dstAddress = m_serverInterfaces[dstServerId].GetAddress(0);
            rdmaHw->AddTableEntry(dstAddress, static_cast<uint32_t>(rdmaNicIndex));
        }
    }
}

int32_t
LeafSpineSimHelper::ResolveEcmpSpineForFlow(uint32_t srcServerId,
                                            uint32_t dstServerId,
                                            uint16_t sport,
                                            uint16_t dport,
                                            uint16_t pg)
{
    (void)pg;

    NS_ABORT_MSG_IF(srcServerId >= GetServerCount(),
                    "ECMP spine log source server id out of range: " << srcServerId);
    NS_ABORT_MSG_IF(dstServerId >= GetServerCount(),
                    "ECMP spine log destination server id out of range: " << dstServerId);
    NS_ABORT_MSG_IF(m_nServersPerLeaf == 0, "ECMP spine log requires servers per leaf > 0");

    const uint32_t srcLeafId = srcServerId / m_nServersPerLeaf;
    const uint32_t dstLeafId = dstServerId / m_nServersPerLeaf;
    if (srcLeafId == dstLeafId)
    {
        return -1;
    }

    Ptr<Node> leafNode = m_leaves.Get(srcLeafId);
    Ptr<Ipv4> ipv4 = leafNode->GetObject<Ipv4>();
    NS_ABORT_MSG_IF(ipv4 == nullptr, "ECMP spine log missing IPv4 on leaf " << srcLeafId);
    Ptr<Ipv4RoutingProtocol> routing = ipv4->GetRoutingProtocol();
    NS_ABORT_MSG_IF(routing == nullptr,
                    "ECMP spine log missing routing protocol on leaf " << srcLeafId);

    UdpHeader udpHeader;
    udpHeader.SetSourcePort(sport);
    udpHeader.SetDestinationPort(dport);
    Ptr<Packet> packet = Create<Packet>(0);
    packet->AddHeader(udpHeader);

    Ipv4Header ipHeader;
    ipHeader.SetSource(m_serverInterfaces[srcServerId].GetAddress(0));
    ipHeader.SetDestination(m_serverInterfaces[dstServerId].GetAddress(0));
    ipHeader.SetProtocol(0x11);
    ipHeader.SetTtl(64);
    ipHeader.SetTos(0);

    Socket::SocketErrno errno_ = Socket::ERROR_NOTERROR;
    Ptr<Ipv4Route> route = routing->RouteOutput(packet, ipHeader, nullptr, errno_);
    NS_ABORT_MSG_IF(route == nullptr,
                    "ECMP spine log failed to resolve route from server "
                        << srcServerId << " to server " << dstServerId);

    Ptr<NetDevice> outputDevice = route->GetOutputDevice();
    for (uint32_t port = m_nServersPerLeaf; port < m_leafDevices[srcLeafId].GetN(); ++port)
    {
        if (m_leafDevices[srcLeafId].Get(port) == outputDevice)
        {
            return static_cast<int32_t>(port - m_nServersPerLeaf);
        }
    }

    NS_ABORT_MSG("ECMP spine log resolved a non-spine output device for server "
                 << srcServerId << " -> " << dstServerId);
}

void
LeafSpineSimHelper::ConfigTopology() 
{
    NS_LOG_FUNCTION(this);

    ConfigTopology(
        8, 
        8, 
        16, 
        DataRate("200Gbps"), 
        DataRate("100Gbps"), 
        MicroSeconds(10),
        MicroSeconds(10));
}

void
LeafSpineSimHelper::ConfigTopology(uint32_t nSpines, uint32_t nLeaves, uint32_t nServersPerLeaf,
                                   DataRate coreLinkCapacity, DataRate edgeLinkCapacity, 
                                   Time coreLinkDelay, Time edgeLinkDelay)
{
    NS_LOG_FUNCTION(this << nSpines << nLeaves << nServersPerLeaf << coreLinkCapacity
                         << edgeLinkCapacity << coreLinkDelay << edgeLinkDelay);
    m_nSpines = nSpines;
    m_nLeaves = nLeaves;
    m_nServersPerLeaf = nServersPerLeaf;
    m_coreLinkCapacity = coreLinkCapacity;
    m_edgeLinkCapacity = edgeLinkCapacity;
    m_coreLinkDelay = coreLinkDelay;
    m_edgeLinkDelay = edgeLinkDelay;

    // TrafficManager must use the actual switch radix, otherwise it will
    // walk ports that do not have queue discs installed.
    m_spineConfig.nPort = m_nLeaves;
    m_leafConfig.nPort = m_nServersPerLeaf + m_nSpines;
    
    m_spineDevices.resize(m_nSpines);
    m_leafDevices.resize(m_nLeaves);
    m_serverDevices.resize(m_nLeaves * m_nServersPerLeaf);

    m_spineInterfaces.resize(m_nSpines);
    m_leafInterfaces.resize(m_nLeaves);
    m_serverInterfaces.resize(m_nLeaves * m_nServersPerLeaf);
}

void
LeafSpineSimHelper::CreateTopology()
{
    NS_LOG_FUNCTION(this);

    m_spines.Create(m_nSpines);
    m_leaves.Create(m_nLeaves);   
    m_servers.Create(m_nServersPerLeaf * m_nLeaves);    

    PointToPointHelper coreLinkHelper;
    coreLinkHelper.SetDeviceAttribute("DataRate", DataRateValue(m_coreLinkCapacity));
    coreLinkHelper.SetDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));
    coreLinkHelper.SetChannelAttribute("Delay", TimeValue(m_coreLinkDelay));
    coreLinkHelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));
    
    QbbPointToPointHelper edgeLinkHelper;
    edgeLinkHelper.SetQbbDeviceAttribute("DataRate", DataRateValue(m_edgeLinkCapacity));
    edgeLinkHelper.SetQbbDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));
    edgeLinkHelper.SetPointToPointDeviceAttribute("DataRate", DataRateValue(m_edgeLinkCapacity));
    edgeLinkHelper.SetPointToPointDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));
    edgeLinkHelper.SetChannelAttribute("Delay", TimeValue(m_edgeLinkDelay));

    NS_LOG_LOGIC("Install links");
    uint32_t serverId = 0;
    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        for (uint32_t j = 0; j < m_nServersPerLeaf; j++)
        {
            NetDeviceContainer nd = edgeLinkHelper.Install(m_leaves.Get(i), m_servers.Get(serverId));
            NS_ASSERT_MSG(DynamicCast<PointToPointNetDevice>(nd.Get(0)) != nullptr,
                          "Leaf endpoint must be PointToPointNetDevice");
            NS_ASSERT_MSG(DynamicCast<QbbNetDevice>(nd.Get(1)) != nullptr,
                          "Server endpoint must be QbbNetDevice");
            m_serverDevices[serverId].Add(nd.Get(1));
            m_leafDevices[i].Add(nd.Get(0));
            serverId++;
        }
    }

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        for (uint32_t j = 0; j < GetLeafCount(); j++)
        {
            NetDeviceContainer nd = coreLinkHelper.Install(m_leaves.Get(j), m_spines.Get(i));
            m_leafDevices[j].Add(nd.Get(0));
            m_spineDevices[i].Add(nd.Get(1));
        }
    }

    NS_LOG_LOGIC("Install Internet Stack");
    InternetStackHelper stackHelper;
    Ipv4GlobalRoutingHelper globalRouting;
    Ipv4ListRoutingHelper list;
    list.Add(globalRouting, 0);
    stackHelper.SetRoutingHelper(list);

    stackHelper.Install(m_spines);    
    stackHelper.Install(m_leaves);
    stackHelper.Install(m_servers);
    InstallRdmaHostStack();

    Ipv4Address network = Ipv4Address("10.0.0.0");
    Ipv4Mask mask = Ipv4Mask("255.255.0.0");
    Ipv4AddressGenerator::Init(network, mask);
    Ipv4Address address;
    Ipv4AddressHelper addressHelper;

    for (uint32_t i = 0; i < GetLeafCount(); i++) 
    {
        address = Ipv4AddressGenerator::NextNetwork(mask);
        addressHelper.SetBase(address, mask);
        for (uint32_t j = 0; j < m_nServersPerLeaf; j++)
        {
            m_leafInterfaces[i].Add(addressHelper.Assign(m_leafDevices[i].Get(j)));
            m_serverInterfaces[j + i * m_nServersPerLeaf].Add(
                addressHelper.Assign(m_serverDevices[j + i * m_nServersPerLeaf]));
        }
    }

    address = Ipv4AddressGenerator::NextNetwork(mask);
    addressHelper.SetBase(address, mask);
    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        for (uint32_t j = 0; j < GetLeafCount(); j++)
        {
            m_spineInterfaces[i].Add(addressHelper.Assign(m_spineDevices[i].Get(j)));
            m_leafInterfaces[j].Add(
                addressHelper.Assign(m_leafDevices[j].Get(i + m_nServersPerLeaf)));
        }
    }

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();
    PopulateRdmaRoutingTables();
}

void
LeafSpineSimHelper::SetupSwitch()
{
    NS_LOG_FUNCTION(this);

    TrafficManagerConfig leafConfig = m_leafConfig;
    leafConfig.egressBufferSizePerPort.resize(leafConfig.nPort);
    for (uint32_t port = 0; port < leafConfig.nPort; ++port)
    {
        const uint64_t sizeBytes = ResolveLeafPortEgressBufferSizeBytes(port);
        leafConfig.egressBufferSizePerPort[port] =
            sizeBytes > 0 ? sizeBytes : leafConfig.egressBufferSize;
    }

    TrafficManagerConfig spineConfig = m_spineConfig;
    spineConfig.egressBufferSizePerPort.resize(spineConfig.nPort);
    for (uint32_t port = 0; port < spineConfig.nPort; ++port)
    {
        const uint64_t sizeBytes = ResolveSpinePortEgressBufferSizeBytes(port);
        spineConfig.egressBufferSizePerPort[port] =
            sizeBytes > 0 ? sizeBytes : spineConfig.egressBufferSize;
    }

    TrafficManagerHelper leafSwitchHelper(leafConfig);
    TrafficManagerHelper spineSwitchHelper(spineConfig);
    spineSwitchHelper.Install(m_spines);
    leafSwitchHelper.Install(m_leaves);

    uint32_t nSwitches = m_nLeaves + m_nSpines;

    m_hbmReadBytes.resize(nSwitches, 0);
    m_hbmWriteBytes.resize(nSwitches, 0);
    m_wbufferReadBytes.resize(nSwitches, 0);
    m_wbufferWriteBytes.resize(nSwitches, 0);
    m_sramReadBytes.resize(nSwitches, 0);
    m_sramWriteBytes.resize(nSwitches, 0);

    m_portSendBytes.resize(nSwitches);

    for (uint32_t i = 0; i < GetSpineCount(); i++) 
    {
        Ptr<TrafficManager> mmu = m_spines.Get(i)->GetObject<TrafficManager>();
        Ptr<VirtualOutputQueueManager> voqManager = mmu->GetVOQManager();
        NS_ASSERT_MSG(voqManager, "LeafSpineSimHelper: missing spine VOQ manager");
        uint32_t nPorts = mmu->GetNPort();
        m_portSendBytes[i].resize(nPorts, 0);
        for (uint32_t port = 0; port < nPorts; ++port)
        {
            const uint64_t voqMaxQueueSizeBytes = ResolveSpinePortVoqMaxQueueSizeBytes(port);
            if (voqMaxQueueSizeBytes > 0)
            {
                for (uint32_t tc = 0; tc < mmu->GetNTrafficClass(); ++tc)
                {
                    voqManager->SetMaxQueueSize(mmu->MapVOQId(port, tc), voqMaxQueueSizeBytes);
                }
            }
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++) 
    {
        Ptr<TrafficManager> mmu = m_leaves.Get(i)->GetObject<TrafficManager>();
        Ptr<VirtualOutputQueueManager> voqManager = mmu->GetVOQManager();
        NS_ASSERT_MSG(voqManager, "LeafSpineSimHelper: missing leaf VOQ manager");
        uint32_t id = i + GetSpineCount();
        uint32_t nPorts = mmu->GetNPort();
        m_portSendBytes[id].resize(nPorts, 0);
        for (uint32_t port = 0; port < nPorts; ++port)
        {
            const uint64_t voqMaxQueueSizeBytes = ResolveLeafPortVoqMaxQueueSizeBytes(port);
            if (voqMaxQueueSizeBytes > 0)
            {
                for (uint32_t tc = 0; tc < mmu->GetNTrafficClass(); ++tc)
                {
                    voqManager->SetMaxQueueSize(mmu->MapVOQId(port, tc), voqMaxQueueSizeBytes);
                }
            }
        }
    }    
}

void
LeafSpineSimHelper::ConfigNormalCDFTraffic(double load, std::string flowSizeCdfFile, Time duration) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_normalLoad = load;
    m_flowSizeNormalCdfFile = flowSizeCdfFile;
    m_normalTrafficDuration = duration;

    if (!m_normalFlowSizeCdf.LoadCdf(m_flowSizeNormalCdfFile))
    {
        NS_FATAL_ERROR("Error when loading CDF file");
        return;
    }
    
    m_rvNormalFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvNormalFlowSizeCdf = m_normalFlowSizeCdf.CreateEmpiricalRv();
    m_rvNormalFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_normalFlowSizeCdf, m_normalLoad)));
}

void
LeafSpineSimHelper::ConfigBurstCDFTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders)
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);

    if ((load + m_normalLoad) > 1) {
        NS_FATAL_ERROR("The load sum should not be bigger than 1.");
    }

    m_burstLoad = load / burstSenders;
    m_flowSizeBurstCdfFile = flowSizeCdfFile;
    m_burstTrafficDuration = duration;
    m_cdfBurstSender = burstSenders;

    if (!m_burstFlowSizeCdf.LoadCdf(m_flowSizeNormalCdfFile))
    {
        NS_FATAL_ERROR("ERROR when loading CDF file");
        return;
    }

    m_rvBurstFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvBurstFlowSizeCdf = m_burstFlowSizeCdf.CreateEmpiricalRv();
    m_rvBurstFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_burstFlowSizeCdf, m_burstLoad)));
}

void
LeafSpineSimHelper::ConfigTraffic()
{
    NS_LOG_FUNCTION(this);
}

void
LeafSpineSimHelper::LoadRdmaFlowsFromCsv(const std::string& path)
{
    std::ifstream input(path);
    if (!input.is_open())
    {
        NS_FATAL_ERROR("Failed to open RDMA flow CSV: " << path);
    }

    std::string header;
    if (!std::getline(input, header))
    {
        NS_FATAL_ERROR("RDMA flow CSV is empty: " << path);
    }
    if (header != "src_server_id,dst_server_id,size_bytes,start_time_ns")
    {
        NS_FATAL_ERROR("Invalid RDMA flow CSV header in " << path << ": " << header);
    }

    m_rdmaFlows.clear();
    std::string line;
    uint32_t lineNo = 1;
    while (std::getline(input, line))
    {
        lineNo++;
        if (line.empty())
        {
            continue;
        }

        std::stringstream ss(line);
        std::string srcText;
        std::string dstText;
        std::string sizeText;
        std::string startText;
        std::string extraText;
        if (!std::getline(ss, srcText, ',') || !std::getline(ss, dstText, ',') ||
            !std::getline(ss, sizeText, ',') || !std::getline(ss, startText, ',') ||
            std::getline(ss, extraText, ','))
        {
            NS_FATAL_ERROR("Invalid RDMA flow CSV row format in " << path << " at line " << lineNo);
        }

        try
        {
            const auto src = static_cast<uint32_t>(std::stoul(srcText));
            const auto dst = static_cast<uint32_t>(std::stoul(dstText));
            const auto size = static_cast<uint64_t>(std::stoull(sizeText));
            const auto start = static_cast<uint64_t>(std::stoull(startText));

            if (size == 0)
            {
                NS_FATAL_ERROR("RDMA flow size must be > 0 in " << path << " at line " << lineNo);
            }
            if (src == dst)
            {
                NS_FATAL_ERROR("RDMA flow src and dst must differ in " << path << " at line " << lineNo);
            }
            if (src >= GetServerCount() || dst >= GetServerCount())
            {
                NS_FATAL_ERROR("RDMA flow server id out of range in " << path << " at line " << lineNo);
            }

            m_rdmaFlows.push_back({src, dst, size, start});
        }
        catch (const std::exception& ex)
        {
            NS_FATAL_ERROR("Invalid RDMA flow numeric field in " << path << " at line " << lineNo
                           << ": " << ex.what());
        }
    }
}

uint32_t
LeafSpineSimHelper::GetSafeDefaultRdmaWindow() const
{
    const uint64_t bdp = static_cast<uint64_t>(std::min(m_edgeLinkCapacity, m_coreLinkCapacity) *
                                               (4 * (m_edgeLinkDelay + m_coreLinkDelay)) / 8);
    if (bdp > std::numeric_limits<uint32_t>::max())
    {
        NS_FATAL_ERROR("Topology BDP exceeds RDMA window limit: " << bdp);
    }
    return static_cast<uint32_t>(bdp);
}

void
LeafSpineSimHelper::ConfigRdmaTraffic(const std::string& rdmaFlowFile)
{
    NS_LOG_FUNCTION(this << rdmaFlowFile);

    // RDMA CSV traffic is an explicit workload; disable the helper's
    // default synthetic CDF traffic when this path is selected.
    m_normalLoad = 0;
    m_burstLoad = 0;

    m_rdmaFlowFile = rdmaFlowFile;
    LoadRdmaFlowsFromCsv(m_rdmaFlowFile);

    m_enableRdmaTraffic = !m_rdmaFlows.empty();
    m_rdmaDefaultBaseRtt = GetRtt();
    m_rdmaDefaultStopTime = m_stopTime;
    m_rdmaNextPort = 20000;
    m_rdmaFctTraceConnected.assign(GetServerCount(), false);
    m_rdmaFctTraceStream = nullptr;
}

void
LeafSpineSimHelper::CreateNormalTraffic()
{
    NS_LOG_FUNCTION(this);
    uint16_t baseListenPort = 1000;
    if (m_flows.size() == 0) // Set up default flow when no flow is added
    {
        return;
    }

    for (auto& flow : m_flows)
    {
        NS_LOG_LOGIC(flow);
        uint16_t listenPort = baseListenPort + m_servers.Get(flow.dstId)->GetNApplications();
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        ApplicationContainer sinkApp;

        AddressValue recvAddress(
            InetSocketAddress(m_serverInterfaces[flow.dstId].GetAddress(0), listenPort));
        ApplicationContainer sourceApp;
        if (m_socketType == "tcp")
        {
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_servers.Get(flow.dstId));
            uint32_t payload = flow.pktSize ? flow.pktSize : DEFAULT_TCPPAYLOAD_BYTES;

            BulkSendHelper tcpSendHelper("ns3::TcpSocketFactory", Address());
            tcpSendHelper.SetAttribute("Remote", recvAddress);
            tcpSendHelper.SetAttribute("SendSize", UintegerValue(payload));
            tcpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            sourceApp = tcpSendHelper.Install(m_servers.Get(flow.srcId));
        }
        else
        {
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_servers.Get(flow.dstId));
            int32_t payload = flow.pktSize ? flow.pktSize : DEFAULT_UDPPAYLOAD_BYTES;

            OnOffHelper udpSendHelper("ns3::UdpSocketFactory", Address());
            udpSendHelper.SetAttribute("Remote", recvAddress);
            udpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            udpSendHelper.SetConstantRate(ConvertPhyRateToAppRate(flow.rate), payload);
            udpSendHelper.SetAttribute("OnTime", StringValue(flow.onTime));
            udpSendHelper.SetAttribute("OffTime", StringValue(flow.offTime));
            sourceApp = udpSendHelper.Install(m_servers.Get(flow.srcId));
        }

        sinkApp.Start(m_startTime);
        sinkApp.Stop(m_stopTime);
        sourceApp.Start(flow.startTime);
        sourceApp.Stop(flow.stopTime);
        m_sinkApps.push_back(sinkApp);
        m_sourceApps.push_back(sourceApp);
    }
}

void
LeafSpineSimHelper::CreateNormalCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvNormalFlowInterval == nullptr || m_rvNormalFlowSizeCdf == nullptr || m_normalLoad ==0)
    {
        NS_FATAL_ERROR("Normal Flow interval and CDF random variables are not created yet");
    }

    std::cout << "Generate Normal CDF flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_normalTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < GetServerCount(); dstId++) 
    {      
        uint32_t port = 5000;
        Time timeFlowStart = Seconds(m_rvNormalFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            uint32_t flowSize = m_rvNormalFlowSizeCdf->GetInteger();
            totalFlowSize += flowSize;
            do
            {
                srcId = rand() % GetServerCount();
            } 
            while (srcId == dstId);
           
            std::cout << "server " << srcId << " send to server " << dstId << 
            " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";
 
            InetSocketAddress remoteAddress(m_serverInterfaces[dstId].GetAddress(0), port);
            BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
            sendHelper.SetAttribute("SendSize", UintegerValue(DEFAULT_TCPPAYLOAD_BYTES));
            sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
            sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
            sendHelper.Install(m_servers.Get(srcId));
            
            PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                        InetSocketAddress(Ipv4Address::GetAny(), port));
            recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
            recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
            recvHelper.Install(m_servers.Get(dstId));
    
            timeFlowStart += Seconds(m_rvNormalFlowInterval->GetValue());
            port++;
            nFlows++;
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
LeafSpineSimHelper::CreateBurstCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvBurstFlowSizeCdf == nullptr || m_rvBurstFlowInterval == nullptr || m_burstLoad == 0)
    {
        NS_FATAL_ERROR("Burst interval and CDF random variables are not created yet");
        return;
    }

    if (m_cdfBurstSender > GetServerCount())
    {
        std::cout << "The burst sender is not legal, we set it to be m_nServers." << std::endl; 
        m_cdfBurstSender = GetServerCount();
    }

    std::cout << "Generate Burst CDF flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_burstTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < GetServerCount(); dstId++) 
    {      
        uint32_t port = 15000;
        Time timeFlowStart = Seconds(m_rvBurstFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            std::vector<uint32_t> burstSenders(GetServerCount(), 0);
            for (uint32_t i = 0; i < m_cdfBurstSender; i++) 
            {
                uint32_t flowSize = m_rvBurstFlowSizeCdf->GetInteger();
                totalFlowSize += flowSize;
                do
                {
                    srcId = rand() % GetServerCount();
                } 
                while (srcId == dstId || burstSenders[srcId] == 1);
           
                burstSenders[srcId] = 1;                

                std::cout << "server " << srcId << " send to server " << dstId << 
                " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";
 
                InetSocketAddress remoteAddress(m_serverInterfaces[dstId].GetAddress(0), port);
                BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
                sendHelper.SetAttribute("SendSize", UintegerValue(DEFAULT_TCPPAYLOAD_BYTES));
                sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
                sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
                sendHelper.Install(m_servers.Get(srcId));
            
                PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                            InetSocketAddress(Ipv4Address::GetAny(), port));
                recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
                recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
                recvHelper.Install(m_servers.Get(dstId));
    
                port++;
                nFlows++;
            }
            timeFlowStart += Seconds(m_rvBurstFlowInterval->GetValue());
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
LeafSpineSimHelper::SetAiWorkloadConfig(const AiWorkloadConfig& config)
{
    m_aiWorkloadHelper.SetConfig(config);
    m_enableAiWorkload = true;
}

void
LeafSpineSimHelper::SetAiWorkloadScenario(const AiWorkloadScenario& scenario)
{
    m_aiWorkloadHelper.SetScenario(scenario);
    m_enableAiWorkload = true;
}

void
LeafSpineSimHelper::EnsureRdmaFctTracing()
{
    if (m_rdmaFctTraceConnected.size() != GetServerCount())
    {
        m_rdmaFctTraceConnected.assign(GetServerCount(), false);
    }
    if (m_aiWorkloadTraceConnected.size() != GetServerCount())
    {
        m_aiWorkloadTraceConnected.assign(GetServerCount(), false);
    }

    if (m_rdmaFctTraceStream == nullptr)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "rdma-fct-" << m_simName << ".csv";
        m_rdmaFctTraceStream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *m_rdmaFctTraceStream->GetStream()
            << "completion_time_ns,start_time_ns,src_ip,dst_ip,src_port,dst_port,pg,size_bytes,fct_ns"
            << std::endl;
    }

    for (uint32_t serverId = 0; serverId < GetServerCount(); ++serverId)
    {
        Ptr<Node> srcNode = m_servers.Get(serverId);
        Ptr<RdmaDriver> rdmaDriver = srcNode->GetObject<RdmaDriver>();
        if (rdmaDriver == nullptr)
        {
            NS_FATAL_ERROR("Missing RdmaDriver on source node " << serverId);
        }

        if (!m_rdmaFctTraceConnected[serverId])
        {
            const bool connected =
                rdmaDriver->TraceConnectWithoutContext("QpComplete",
                                                       MakeCallback(&LeafSpineSimHelper::TraceRdmaFlowCompletion,
                                                                    this));
            if (!connected)
            {
                NS_FATAL_ERROR("Failed to connect RDMA QpComplete trace on source node "
                               << serverId);
            }
            m_rdmaFctTraceConnected[serverId] = true;
        }

        if (m_enableAiWorkload && !m_aiWorkloadTraceConnected[serverId])
        {
            const bool connected =
                rdmaDriver->TraceConnectWithoutContext("QpComplete",
                                                       MakeCallback(&WorkloadTracker::OnFlowComplete,
                                                                    &WorkloadTracker::GetInstance()));
            if (!connected)
            {
                NS_FATAL_ERROR("Failed to connect AI workload QpComplete trace on source node "
                               << serverId);
            }
            m_aiWorkloadTraceConnected[serverId] = true;
        }
    }
}

void
LeafSpineSimHelper::CreateRdmaTraffic()
{
    NS_LOG_FUNCTION(this);

    if (!m_enableRdmaTraffic || m_rdmaFlows.empty())
    {
        return;
    }

    const uint32_t window = m_rdmaWindow != 0 ? m_rdmaWindow : GetSafeDefaultRdmaWindow();
    EnsureRdmaFctTracing();

    for (const auto& flow : m_rdmaFlows)
    {
        Ptr<Node> srcNode = m_servers.Get(flow.srcServerId);
        if (m_rdmaNextPort > std::numeric_limits<uint16_t>::max() - 1)
        {
            NS_FATAL_ERROR("RDMA port space exhausted while creating traffic");
        }

        const Ipv4Address sip = m_serverInterfaces[flow.srcServerId].GetAddress(0);
        const Ipv4Address dip = m_serverInterfaces[flow.dstServerId].GetAddress(0);
        const uint16_t sport = m_rdmaNextPort++;
        const uint16_t dport = m_rdmaNextPort++;

        RdmaClientHelper rdmaHelper(m_rdmaDefaultPg,
                                    sip,
                                    dip,
                                    sport,
                                    dport,
                                    flow.sizeBytes,
                                    window,
                                    m_rdmaDefaultBaseRtt,
                                    m_rdmaDefaultStopTime);
        ApplicationContainer sourceApp = rdmaHelper.Install(srcNode);
        sourceApp.Start(NanoSeconds(flow.startTimeNs));
        sourceApp.Stop(m_rdmaDefaultStopTime);
        m_sourceApps.push_back(sourceApp);
    }
}


void 
LeafSpineSimHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_enableAiWorkload && m_aiWorkloadHelper.HasWorkload())
    {
        m_rdmaDefaultBaseRtt = GetRtt();
        m_rdmaDefaultStopTime = m_stopTime;
        m_rdmaNextPort = 20000;
        EnsureRdmaFctTracing();

        AiWorkloadTopologyContext context;
        context.allNodes = m_servers;
        context.addresses.reserve(m_serverInterfaces.size());
        for (const auto& iface : m_serverInterfaces)
        {
            context.addresses.push_back(iface.GetAddress(0));
        }
        for (uint32_t serverId = 0; serverId < GetServerCount(); ++serverId)
        {
            context.sportMap[serverId] = 20000;
            context.dportMap[serverId] = 30000;
        }
        context.simName = m_simName;
        context.pg = m_rdmaDefaultPg;
        context.window = m_rdmaWindow != 0 ? m_rdmaWindow : GetSafeDefaultRdmaWindow();
        context.rtt = GetRtt().GetNanoSeconds();
        context.stopTime = m_stopTime;
        context.ecmpSpineResolver =
            [this](uint32_t srcServerId,
                   uint32_t dstServerId,
                   uint16_t sport,
                   uint16_t dport,
                   uint16_t pg) {
                return ResolveEcmpSpineForFlow(srcServerId, dstServerId, sport, dport, pg);
            };
        m_aiWorkloadHelper.Install(context);
        return;
    }

    if (!m_flows.empty())
    {
        CreateNormalTraffic();
    }
    if (m_normalLoad > 0)
    {
        CreateNormalCDFTraffic();
    }
    if (m_burstLoad > 0)
    {
        CreateBurstCDFTraffic();
    }
    if (m_enableRdmaTraffic && !m_rdmaFlows.empty())
    {
        CreateRdmaTraffic();
    }
}

void
LeafSpineSimHelper::SetupRouterPacketFilterDefault()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetSpineCount(); i++) {
        Ptr<TrafficControlLayer> tc = m_spines.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each output port
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_spineDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        m_rdmaDataTrafficClass);
            rootFilter->AddClassifyRule(RDMA_ACK_PROTOCOL,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootFilter->AddClassifyRule(RDMA_NACK_PROTOCOL,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++) {
        Ptr<TrafficControlLayer> tc = m_leaves.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each output port
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_leafDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        m_rdmaDataTrafficClass);
            rootFilter->AddClassifyRule(RDMA_ACK_PROTOCOL,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootFilter->AddClassifyRule(RDMA_NACK_PROTOCOL,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }
}

void
LeafSpineSimHelper::SetupRouterPacketFilter8COS()
{
    NS_LOG_FUNCTION(this);
    
    for (uint32_t i = 0; i < GetSpineCount(); i++) {
        Ptr<TrafficControlLayer> tc = m_spines.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each output port
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_spineDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t dport = 0; dport <= 65535; dport++) {
                rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            Ipv4Address::GetZero(),
                                            Ipv4Address::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            0,
                                            0xffff,
                                            dport,
                                            dport,
                                            dport % 8);
            }
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++) {
        Ptr<TrafficControlLayer> tc = m_leaves.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each output port
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_leafDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t dport = 0; dport <= 65535; dport++) {
                rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            Ipv4Address::GetZero(),
                                            Ipv4Address::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            Ipv4Mask::GetZero(),
                                            0,
                                            0xffff,
                                            dport,
                                            dport,
                                            dport % 8);
            }
            rootQdisc->AddPacketFilter(rootFilter);
        }
    }
}

void
LeafSpineSimHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterDefault();
}

void
LeafSpineSimHelper::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);

    TrafficControlHelper tcHelper;
    
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_hostQueueDiscBytes)));

    for (uint32_t i = 0; i < GetServerCount(); i++)
    {
        NS_LOG_LOGIC("Install traffic control on host" << i);
        Ptr<NetDevice> dev = m_serverDevices[i].Get(0);
        Ptr<TrafficControlLayer> tc = m_servers.Get(i)->GetObject<TrafficControlLayer>();
        if (tc->GetRootQueueDiscOnDevice(dev) != nullptr)
        {
            tc->DeleteRootQueueDiscOnDevice(dev);
        }

        tcHelper.Install(dev);
    }
}

void
LeafSpineSimHelper::SetHostQueueDiscBytes(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_hostQueueDiscBytes = size;
}

uint64_t
LeafSpineSimHelper::GetHostQueueDiscBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_hostQueueDiscBytes;
}

void
LeafSpineSimHelper::SetupRouterQueueDisc()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        Ptr<Node> node = m_spines.Get(i);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<NetDevice> dev = m_spineDevices[i].Get(j);
            if (tc->GetRootQueueDiscOnDevice(dev) != nullptr)
            {
                tc->DeleteRootQueueDiscOnDevice(dev);
            }
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        Ptr<Node> node = m_leaves.Get(i);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<NetDevice> dev = m_leafDevices[i].Get(j);
            if (tc->GetRootQueueDiscOnDevice(dev) != nullptr)
            {
                tc->DeleteRootQueueDiscOnDevice(dev);
            }
        }
    }
    
    // 1st layer:                 sp
    // 2nd layer: cs0, cs1, cs2, cs3, cs4, cs5, cs6, cs7
    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    
    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {     
        QueueDiscContainer rootQdiscs = tcHelper.Install(m_spineDevices[i]);

        // Install qdiscs for each output port
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            const QueueSize portQueueSize = ResolveSpinePortQueueSize(j);
            m_spineQdiscFactory.Set("MaxSize", QueueSizeValue(portQueueSize));

            // layer 1: sp scheduler
            Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(j)->GetObject<PrioQueueDisc>();
            NS_ASSERT_MSG(rootQdisc, "LeafSpineSimHelper: can not get root qdisc");
            rootQdisc->SetLayerId(QueueDisc::priority);
            rootQdisc->SetMaxSize(portQueueSize);

            // layer 2: 8 priority
            for (uint32_t prio = 0; prio < m_spineConfig.nTrafficClass; prio++) {
                Ptr<OutputQueueDisc> leafQdisc = m_spineQdiscFactory.Create<OutputQueueDisc>();
                leafQdisc->SetLayerId(QueueDisc::fifo);
                NS_ASSERT_MSG(leafQdisc, "LeafSpineSimHelper: cannot create leaf qdisc");
                Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
                leafCls->SetQueueDisc(leafQdisc);
                rootQdisc->AddQueueDiscClass(leafCls);
            }
        }        
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        QueueDiscContainer rootQdiscs = tcHelper.Install(m_leafDevices[i]);

        // Install qdiscs for each output port
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            const QueueSize portQueueSize = ResolveLeafPortQueueSize(j);
            m_leafQdiscFactory.Set("MaxSize", QueueSizeValue(portQueueSize));

            // layer 1: sp scheduler
            Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(j)->GetObject<PrioQueueDisc>();
            NS_ASSERT_MSG(rootQdisc, "LeafSpineSimHelper: can not get root qdisc");
            rootQdisc->SetLayerId(QueueDisc::priority);
            rootQdisc->SetMaxSize(portQueueSize);

            // layer 2: 8 priority
            for (uint32_t prio = 0; prio < m_leafConfig.nTrafficClass; prio++) {
                Ptr<OutputQueueDisc> leafQdisc = m_leafQdiscFactory.Create<OutputQueueDisc>();
                leafQdisc->SetLayerId(QueueDisc::fifo);
                NS_ASSERT_MSG(leafQdisc, "LeafSpineSimHelper: cannot create leaf qdisc");
                Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
                leafCls->SetQueueDisc(leafQdisc);
                rootQdisc->AddQueueDiscClass(leafCls);
            }
        }
    }
}

void
LeafSpineSimHelper::TraceTrafficManager()
{
    NS_LOG_FUNCTION(this);

    if (m_enableSwitchSummary)
    {
        AsciiTraceHelper ascii;
        m_switchSummaryStream =
            ascii.CreateFileStream(ResolveOutputPath("switch-summary-" + m_simName + ".csv"));
        *m_switchSummaryStream->GetStream()
            << "role,index,arrived_pkts,arrived_bytes,dropped_pkts,dropped_bytes,drop_rate,"
               "sram_dropped_pkts,dram_dropped_pkts,aqm_dropped_pkts"
            << std::endl;
    }

    if (m_enableGlobalStatsTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        // global statistic
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "mmu-stats-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts,sram_dropped_pkts,sram_dropped_bytes,dram_dropped_pkts,dram_dropped_bytes,aqm_dropped_pkts,aqm_dropped_bytes" 
                << std::endl;

            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "mmu-stats-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts,sram_dropped_pkts,sram_dropped_bytes,dram_dropped_pkts,dram_dropped_bytes,aqm_dropped_pkts,aqm_dropped_bytes" 
                << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<TrafficManager> mmu = m_spines.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketDrop",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketEnqueue",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketDequeue",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketEvict",
                MakeBoundCallback(&TraceGlobalStats, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<TrafficManager> mmu = m_leaves.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketDrop",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketEnqueue",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketDequeue",
                MakeBoundCallback(&TraceGlobalStats, streams));
            mmu->TraceConnectWithoutContext(
                "PacketEvict",
                MakeBoundCallback(&TraceGlobalStats, streams));
        }
    }

    if (m_enableVOQUsageTracing) {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "voq-stats-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,port,priority,sram_buffered_bytes,sram_buffer_occupy,dram_buffered_bytes,dram_buffer_occupy,total_buffered_bytes,total_dropped_bytes,total_dropped_pkts,state,sram_unique_dequeue_pkts,dram_unique_dequeue_pkts,sram_unique_dequeue_prob" 
                << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "voq-stats-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,port,priority,sram_buffered_bytes,sram_buffer_occupy,dram_buffered_bytes,dram_buffer_occupy,total_buffered_bytes,total_dropped_bytes,total_dropped_pkts,state,sram_unique_dequeue_pkts,dram_unique_dequeue_pkts,sram_unique_dequeue_prob" 
                << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<VirtualOutputQueueManager> voqManager = m_spines.Get(i)->GetObject<VirtualOutputQueueManager>();

            voqManager->TraceConnectWithoutContext(
                "PacketDrop",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketEnqueue",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketDequeue",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketEvict",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<VirtualOutputQueueManager> voqManager = m_leaves.Get(i)->GetObject<VirtualOutputQueueManager>();

            voqManager->TraceConnectWithoutContext(
                "PacketDrop",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketEnqueue",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketDequeue",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
            voqManager->TraceConnectWithoutContext(
                "PacketEvict",
                MakeBoundCallback(static_cast<VoqUsageTraceFn>(&TraceVOQUsage), streams));
        }
    }

    if (m_enablePacketArrivalTracing) {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "packet-admin-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,port,priority,bm_result,avg_voq_bytes,voq_bytes,diff,voq_dequeue_bytes,rank" 
                << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "packet-admin-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() 
                << "time,port,priority,bm_result" 
                << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<TrafficManager> mmu = m_spines.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketArrive",
                MakeBoundCallback(&TracePacketArrival, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<TrafficManager> mmu = m_leaves.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketArrive",
                MakeBoundCallback(&TracePacketArrival, streams));

        }
    }
}

void
LeafSpineSimHelper::TraceOnChipBuffer()
{
    NS_LOG_FUNCTION(this);

    if (m_enableSramBufferUsageTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "sram-buffer-usage-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_sram_buffers,free_sram_bytes,allocated_sram_buffers,allocated_sram_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "sram-buffer-usage-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_sram_buffers,free_sram_bytes,allocated_sram_buffers,allocated_sram_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OnChipBuffer> onChipBuffer = m_spines.Get(i)->GetObject<OnChipBuffer>();

            onChipBuffer->TraceConnectWithoutContext(
                "SramBufferAlloc",
                MakeBoundCallback(&TraceSramBufferUsage, streams));
            onChipBuffer->TraceConnectWithoutContext(
                "SramBufferFree",
                MakeBoundCallback(&TraceSramBufferUsage, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OnChipBuffer> onChipBuffer = m_leaves.Get(i)->GetObject<OnChipBuffer>();

            onChipBuffer->TraceConnectWithoutContext(
                "SramBufferAlloc",
                MakeBoundCallback(&TraceSramBufferUsage, streams));
            onChipBuffer->TraceConnectWithoutContext(
                "SramBufferFree",
                MakeBoundCallback(&TraceSramBufferUsage, streams));
        }
    }

    if (m_enableSramThroughputTracing) {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            m_sramReadBytes[i] = 0;
            m_sramWriteBytes[i] = 0;
            std::stringstream traceFname;
            traceFname << "sram-throughput-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            m_sramReadBytes[i+m_nSpines] = 0;
            m_sramWriteBytes[i+m_nSpines] = 0;
            std::stringstream traceFname;
            traceFname << "sram-throughput-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OnChipBuffer> onChipBuffer = m_spines.Get(i)->GetObject<OnChipBuffer>();

            onChipBuffer->TraceConnectWithoutContext(
                "SramReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_sramReadBytes[i]));
            onChipBuffer->TraceConnectWithoutContext(
                "SramWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_sramWriteBytes[i]));

            Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                                &TraceMemoryThroughput,
                                streams[i],
                                &m_sramReadBytes[i],
                                &m_sramWriteBytes[i],
                                0,
                                0,
                                m_sramThroughputMeasureWindow);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OnChipBuffer> onChipBuffer = m_leaves.Get(i)->GetObject<OnChipBuffer>();

            onChipBuffer->TraceConnectWithoutContext(
                "SramReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_sramReadBytes[i+m_nSpines]));
            onChipBuffer->TraceConnectWithoutContext(
                "SramWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_sramWriteBytes[i+m_nSpines]));

            Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                                &TraceMemoryThroughput,
                                streams[i+m_nSpines],
                                &m_sramReadBytes[i+m_nSpines],
                                &m_sramWriteBytes[i+m_nSpines],
                                0,
                                0,
                                m_sramThroughputMeasureWindow);
        }
    }
}

void
LeafSpineSimHelper::TraceOffChipBuffer()
{
    NS_LOG_FUNCTION(this);

    if (!m_spineConfig.UsesOffChipBuffer() && !m_leafConfig.UsesOffChipBuffer())
    {
        return;
    }

    if (m_enableWriteBufferUsageTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "wbuffer-usage-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_wbuffer_buffers,free_wbuffer_bytes,allocated_wbuffer_buffers,allocated_wbuffer_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "wbuffer-usage-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_wbuffer_buffers,free_wbuffer_bytes,allocated_wbuffer_buffers,allocated_wbuffer_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_spines.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "WcacheAlloc",
                MakeBoundCallback(&TraceWriteBufferUsage, streams));
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheFree",
                MakeBoundCallback(&TraceWriteBufferUsage, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_leaves.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "WcacheAlloc",
                MakeBoundCallback(&TraceWriteBufferUsage, streams));
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheFree",
                MakeBoundCallback(&TraceWriteBufferUsage, streams));
        }
    }

    if (m_enableDramBufferUsageTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "dram-buffer-usage-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_dram_buffers,free_dram_bytes,allocated_dram_buffers,allocated_dram_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "dram-buffer-usage-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,free_dram_buffers,free_dram_bytes,allocated_dram_buffers,allocated_dram_bytes" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_spines.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "DramBufferAlloc",
                MakeBoundCallback(&TraceDramBufferUsage, streams));
            offChipBuffer->TraceConnectWithoutContext(
                "DramBufferFree",
                MakeBoundCallback(&TraceDramBufferUsage, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_leaves.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "DramBufferAlloc",
                MakeBoundCallback(&TraceDramBufferUsage, streams));
            offChipBuffer->TraceConnectWithoutContext(
                "DramBufferFree",
                MakeBoundCallback(&TraceDramBufferUsage, streams));
        }
    }

    // Note: for Wcache The Write throughput is the Bandwidth 
    // from Outside writing into WCache. But for Read Bandwidth,
    // it only to log the Port Wcache read Bandwidth, to compare
    // the read bandwidth.
    if (m_enableWBufferThroughputTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "wbuffer-throughput-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
            m_wbufferReadBytes[i] = 0;
            m_wbufferWriteBytes[i] = 0;
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "wbuffer-throughput-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
            m_wbufferReadBytes[i+m_nSpines] = 0;
            m_wbufferWriteBytes[i+m_nSpines] = 0;
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_spines.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }
            
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferReadBytes[i]));
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferWriteBytes[i]));
            
            Simulator::Schedule(m_startTime + m_wbufferThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            streams[i],
                            &m_wbufferReadBytes[i],
                            &m_wbufferWriteBytes[i],
                            0,
                            0,
                            m_wbufferThroughputMeasureWindow);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_leaves.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }
            
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferReadBytes[i+m_nSpines]));
            offChipBuffer->TraceConnectWithoutContext(
                "WcacheWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferWriteBytes[i+m_nSpines]));
            
            Simulator::Schedule(m_startTime + m_wbufferThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            streams[i+m_nSpines],
                            &m_wbufferReadBytes[i+m_nSpines],
                            &m_wbufferWriteBytes[i+m_nSpines],
                            0,
                            0,
                            m_wbufferThroughputMeasureWindow);
        }
    }

    if (m_enableHbmThroughputTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "dram-throughput-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
            m_hbmReadBytes[i] = 0;
            m_hbmWriteBytes[i] = 0;
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "dram-throughput-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
            streams.emplace_back(stream);
            m_hbmReadBytes[i+m_nSpines] = 0;
            m_hbmWriteBytes[i+m_nSpines] = 0;
        }
        
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_spines.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "DramReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmReadBytes[i]));
            offChipBuffer->TraceConnectWithoutContext(
                "DramWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmWriteBytes[i]));
            Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                                &TraceMemoryThroughput,
                                streams[i],
                                &m_hbmReadBytes[i],
                                &m_hbmWriteBytes[i],
                                0,
                                0,
                                m_hbmThroughputMeasureWindow);
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<OffChipBuffer> offChipBuffer = m_leaves.Get(i)->GetObject<OffChipBuffer>();
            if (offChipBuffer == nullptr) {
                continue;
            }

            offChipBuffer->TraceConnectWithoutContext(
                "DramReadDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmReadBytes[i+m_nSpines]));
            offChipBuffer->TraceConnectWithoutContext(
                "DramWriteDone",
                MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmWriteBytes[i+m_nSpines]));
            Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                                &TraceMemoryThroughput,
                                streams[i+m_nSpines],
                                &m_hbmReadBytes[i+m_nSpines],
                                &m_hbmWriteBytes[i+m_nSpines],
                                0,
                                0,
                                m_hbmThroughputMeasureWindow);
        }
    }
}

void
LeafSpineSimHelper::TracePort()
{
    NS_LOG_FUNCTION(this);

    if (m_enablePortThroughputTracing) {
        // trace all router ports
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++) {
                Ptr<NetDevice> nd = m_spineDevices[i].Get(j);
                nd->TraceConnectWithoutContext(
                    "PhyTxEnd", 
                    MakeBoundCallback(static_cast<PortTxTraceFn>(&TracePortTxComplete),
                                      &m_portSendBytes[i][j])
                );
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++) {
                Ptr<NetDevice> nd = m_leafDevices[i].Get(j);
                nd->TraceConnectWithoutContext(
                    "PhyTxEnd", 
                    MakeBoundCallback(static_cast<PortTxTraceFn>(&TracePortTxComplete),
                                      &m_portSendBytes[i + m_nSpines][j])
                );
            }
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++) {
                AsciiTraceHelper ascii;
                std::stringstream traceFname;
                traceFname << "port-throughput-" << m_simName << "-spine-" << i << "-port-" << j << ".csv";
                Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
                *stream->GetStream() << "start,end,send_rate" << std::endl;
                
                Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                    &TracePortThroughput,
                                    stream,
                                    &m_portSendBytes[i][j],
                                    m_portThroughputMeasureWindow);
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++) {
                AsciiTraceHelper ascii;
                std::stringstream traceFname;
                traceFname << "port-throughput-" << m_simName << "-leaf-" << i << "-port-" << j << ".csv";
                Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
                *stream->GetStream() << "start,end,send_rate" << std::endl;
                
                Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                    &TracePortThroughput,
                                    stream,
                                    &m_portSendBytes[i+m_nSpines][j],
                                    m_portThroughputMeasureWindow);
            }
        }
    }

    if (m_enablePacketReadLatencyTracing) {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "packet-read-latency-" << m_simName << "-spine-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,port,priority,start,queue_end,arrive,depart,end,delay,queuing_delay,memory_delay,actual_delay" << std::endl;
            streams.emplace_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "packet-read-latency-" << m_simName << "-leaf-" << i << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *stream->GetStream() << "time,port,priority,start,queue_end,arrive,depart,end,delay,queuing_delay,memory_delay,actual_delay" << std::endl;
            streams.emplace_back(stream);
        }
        
        for (uint32_t i = 0; i < GetSpineCount(); i++) {
            Ptr<TrafficManager> mmu = m_spines.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketReadLatency",
                MakeBoundCallback(&TracePacketReadDelay, streams)); 
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) {
            Ptr<TrafficManager> mmu = m_leaves.Get(i)->GetObject<TrafficManager>();

            mmu->TraceConnectWithoutContext(
                "PacketReadLatency",
                MakeBoundCallback(&TracePacketReadDelay, streams)); 
        }
    }
}

}//namespace hb

} // namespace ns3
