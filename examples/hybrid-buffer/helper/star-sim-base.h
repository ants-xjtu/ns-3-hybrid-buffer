#ifndef HYBRID_BUFFER_STAR_SIMULATION_BASE_H
#define HYBRID_BUFFER_STAR_SIMULATION_BASE_H

#include "sim-helper.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ns3
{

namespace hb
{

// StarSimBase: A base class stands for one center switch node
// and multi host node link to the center switch, which is like a star.
class StarSimBase : public SimHelper
{
  public:
    StarSimBase(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimBase() override;

    void ConfigTopology() override
    {
        ConfigTopology(3, DataRate("100Gbps"), MicroSeconds(10));
    }

    void ConfigTopology(uint32_t nHost, DataRate linkCapacity, Time linkDelay);

    void ConfigTopology(uint32_t nHost,
                        DataRate recvLinkCapacity,
                        DataRate sendLinkCapacity,
                        Time linkDelay);

    void CreateTopology() override;
    void SetupHostQueueDisc() override;
    void SetupRouterQueueDisc() override;
    void SetupSimulator() override;
    void AttachMemorySystem() override;
    void SetupSwitch() override;

    // void TraceSocket() override;
    void TraceTrafficManager() override;
    void TraceOffChipBuffer() override;
    void TraceOnChipBuffer() override;
    void TracePort() override;

    void Finish() override;

    Time GetRtt() override;

    uint64_t GetBdp() override;

    void EnableDramThroughputTracing(Time measureWindow = MicroSeconds(10));
    void EnableWCacheThroughputTracing(Time measureWindow = MicroSeconds(10));
    void EnableSramThroughputTracing(Time measureWindow = MicroSeconds(10));
    void EnableSramBufferUsageTracing();
    void EnableDramBufferUsageTracing();
    void EnableWCacheUsageTracing();
    void EnableVOQStatsTracing();
    void EnableTrafficManagerStatsTracing();
    void EnableCongestedVoqTracing();
    void EnablePortThroughputTracing(Time measureWindow = MicroSeconds(10));
    void EnablePacketReadLatencyTracing();
    void EnableAverageVOQUsageTracing();
    void EnablePacketArrivalTracing();
    void EnableDramSchedulerTracing();
    void EnableEgressPortTracing();

    void EnableAllTracing(Time measureWindow = MicroSeconds(10));
    void SetTracePorts(const std::vector<uint32_t>& ports);
    void ClearTracePorts();

    Ptr<Node> GetHostNode(uint32_t i) const;
    Ptr<NetDevice> GetHostDevice(uint32_t i) const;

    void SetRouterConfig(TrafficManagerConfig routerConfig);
    const TrafficManagerConfig& GetRouterConfig() const;

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNTrafficClass(uint32_t nTrafficClass);
    uint32_t GetNTrafficClass() const;

    void SetSramBufferSize(uint32_t sramBufferSize);
    uint32_t GetSramBufferSize() const;

    void SetSramBufferNum(uint32_t sramBufferNum);
    uint32_t GetSramBufferNum() const;

    void SetDramBufferSize(uint32_t dramBufferSize);
    uint32_t GetDramBufferSize() const;

    void SetDramBufferNum(uint32_t dramBufferNum);
    uint32_t GetDramBufferNum() const;

    void SetWCacheChunckSize(uint32_t wcacheChunckSize);
    uint32_t GetWCacheChunckSize() const;

    void SetWCacheChunckNum(uint32_t wcacheChunckNum);
    uint32_t GetWCacheChunckNum() const;

    void SetDramAtomicOpsize(uint32_t dramAtomicOpsize);
    uint32_t GetDramAtomicOpsize() const;

    void SetNDramChannel(uint32_t nDramChannel);
    uint32_t GetNDramChannel() const;

    void SetDramClockPeriod(Time period);
    Time GetDramClockPeriod() const;

    void SetDramConfigPath(std::string& configPath);
    const std::string& GetDramConfigPath() const;

    void SetEgressBufferSize(uint64_t size);
    uint64_t GetEgressBufferSize() const;

    void SetRouterVoqMaxQueueSize(uint64_t sizeBytes);
    uint64_t GetRouterVoqMaxQueueSize() const;

    void SetHostQueueDiscBytes(uint64_t size);
    uint64_t GetHostQueueDiscBytes() const;

    void SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy policy);
    TrafficManagerConfig::BufferManagerPolicy GetBMPolicy() const;

    void SetBufferModel(TrafficManagerConfig::BufferModel model);
    TrafficManagerConfig::BufferModel GetBufferModel() const;

    bool ConfigureDtVariant(const std::string& name);
    bool ConfigureBbmVariant(const std::string& name);

    void SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy policy);
    TrafficManagerConfig::AdmissionPolicy GetAdminPolicy() const;

    void SetScheduleHierarchy(TrafficManagerConfig::ScheduleHierarchy qos);
    TrafficManagerConfig::ScheduleHierarchy GetScheduleHierarchy() const;

    void AddProtectedQueue(uint32_t port, uint32_t tc);

  protected:
    // topology parameters
    uint32_t m_nHost; //!< Number of host nodes (router ports)

    DataRate
        m_routerRecvLinkCapacity; //!< Link capacity between the hub node and each receiver node
    DataRate
        m_routerSendLinkCapacity; //!< Link capacity between the hub node and each receiver node
    Time m_linkDelay;

    Ptr<Node> m_router;                        //!< Router node
    NetDeviceContainer m_routerDevices;        //!< Router node NetDevices
    NodeContainer m_host;                      //!< Host nodes
    NetDeviceContainer m_hostDevices;          //!< Host nodes NetDevices
    Ipv4InterfaceContainer m_routerInterfaces; //!< IPv4 hub interfaces
    Ipv4InterfaceContainer m_hostInterfaces;   //!< IPv4 spoke nodes interfaces

    Ptr<SwitchSimulatorImpl> m_starSim; //! < Ns3 simulator for star topology

    ObjectFactory m_routerQdiscFactory;
    ObjectFactory m_simulatorFactory;

    TrafficManagerConfig m_routerConfig;
    uint64_t m_routerVoqMaxQueueSizeBytes;
    uint64_t m_hostQueueDiscBytes;

    std::vector<uint16_t> m_listenPorts;

    // Tracing
    // Throughput
    bool m_enableDramThroughputTracing;
    bool m_enableWCacheThroughputTracing;
    bool m_enableSramThroughputTracing;
    bool m_enablePortThroughputTracing;
    // statistics in one window
    uint64_t m_dramReadBytes;
    uint64_t m_dramWriteBytes;
    uint64_t m_wcacheReadBytes;
    uint64_t m_wcacheWriteBytes;
    uint64_t m_sramReadBytes;
    uint64_t m_sramWriteBytes;
    std::vector<uint64_t> m_portSendBytes;
    std::vector<uint32_t> m_tracePorts;
    // window
    Time m_dramThroughputMeasureWindow;
    Time m_wcacheThroughputMeasureWindow;
    Time m_sramThroughputMeasureWindow;
    Time m_portThroughputMeasureWindow;
    // statistics
    bool m_enableSramBufferUsageTracing;
    bool m_enableWCacheUsageTracing;
    bool m_enableDramBufferUsageTracing;
    bool m_enableTrafficManagerStatsTracing; // global statistics
    bool m_enableCongestedVoqTracing;
    bool m_enableVOQStatsTracing;
    bool m_enablePacketReadLatencyTracing;
    bool m_enablePacketArrivalTracing;
    bool m_enableAverageVOQUsageTracing;
    bool m_enableDramSchedulerTracing;
    bool m_enableEgressPortTracing;
};

} // namespace hb

typedef enum
{
    PacketRead = 0,
    PacketReadWCache = 1,
    PacketWrite = 2
} RwType;

inline void
TraceSramBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t nFreeSramBuffer = onChipBuffer->GetNFreeOnChipBuffer();
    uint64_t nAllocatedSramBuffer = onChipBuffer->GetNAllocatedOnChipBuffer();
    uint64_t sramBufferSize = onChipBuffer->GetOnChipBufferSize();

    *stream->GetStream() << now.GetSeconds() << "," << nFreeSramBuffer << ","
                         << nFreeSramBuffer * sramBufferSize << "," << nAllocatedSramBuffer << ","
                         << nAllocatedSramBuffer * sramBufferSize << std::endl;
}

inline void
TraceWCacheUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeWCacheCunck = offChipBuffer->GetNFreeWcacheCunck();
    uint64_t nAllocatedWCacheChunck = offChipBuffer->GetNAllocatedWcacheChunck();
    uint64_t wcacheChunckSize = offChipBuffer->GetWcacheChunckSize();

    *stream->GetStream() << now.GetSeconds() << "," << nFreeWCacheCunck << ","
                         << nFreeWCacheCunck * wcacheChunckSize << "," << nAllocatedWCacheChunck
                         << "," << nAllocatedWCacheChunck * wcacheChunckSize << std::endl;
}

inline void
TraceDramBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeDramBuffer = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t nAllocatedDramBuffer = offChipBuffer->GetNAllocatedOffChipBuffer();
    uint64_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();

    *stream->GetStream() << now.GetSeconds() << "," << nFreeDramBuffer << ","
                         << nFreeDramBuffer * dramBufferSize << "," << nAllocatedDramBuffer << ","
                         << nAllocatedDramBuffer * dramBufferSize << std::endl;
}

inline void
TraceTrafficManagerStats(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<TrafficManager> mmu = node->GetObject<TrafficManager>();

    // acquire voq statics
    uint64_t nSramBufferedBytes = mmu->GetNTotalSramBufferedBytes();
    uint64_t nDramBufferedBytes = mmu->GetNTotalDramBufferedBytes();
    uint64_t nTotalBufferedBytes = mmu->GetNTotalBufferedBytes();
    uint64_t nSramBufferedPackets = mmu->GetNTotalSramBufferedPackets();
    uint64_t nDramBufferedPackets = mmu->GetNTotalDramBufferedPackets();
    uint64_t nTotalBufferedPackets = mmu->GetNTotalBufferedPackets();
    uint64_t nTotalDroppedBytes = mmu->GetNTotalDroppedBytes();
    uint64_t nTotalDroppedPackets = mmu->GetNTotalDroppedPackets();
    uint64_t nSramDroppedPackets = mmu->GetNTotalSramDroppedPackets();
    uint64_t nSramDroppedBytes = mmu->GetNTotalSramDroppedBytes();
    uint64_t nDramDroppedPackets = mmu->GetNTotalDramDroppedPackets();
    uint64_t nDramDroppedBytes = mmu->GetNTotalDramDroppedBytes();
    uint64_t nAqmDroppedPackets = mmu->GetNTotalAqmDroppedPackets();
    uint64_t nAqmDroppedBytes = mmu->GetNTotalAqmDroppedBytes();

    *stream->GetStream() << now.GetSeconds() << "," << nSramBufferedBytes << ","
                         << nSramBufferedPackets << "," << nDramBufferedBytes << ","
                         << nDramBufferedPackets << "," << nTotalBufferedBytes << ","
                         << nTotalBufferedPackets << "," << nTotalDroppedBytes << ","
                         << nTotalDroppedPackets << "," << nSramDroppedPackets << ","
                         << nSramDroppedBytes << "," << nDramDroppedPackets << ","
                         << nDramDroppedBytes << "," << nAqmDroppedPackets << ","
                         << nAqmDroppedBytes << std::endl;
}

inline void
TraceCongestedVoqCount(Ptr<OutputStreamWrapper> stream,
                       uint32_t congestedVoqCount,
                       Ptr<const Node> node)
{
    (void)node;
    *stream->GetStream() << Simulator::Now().GetSeconds() << "," << congestedVoqCount << std::endl;
}

inline void
TraceVOQStats(Ptr<OutputStreamWrapper> stream, uint32_t id, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = node->GetObject<TrafficManager>();

    // acquire voq statics
    uint64_t nSramTotalBytes = voqManager->GetNSramTotalBytes(id);
    uint32_t nSramTotalPackets = voqManager->GetNSramTotalPackets(id);
    uint64_t nDramTotalBytes = voqManager->GetNDramTotalBytes(id);
    uint64_t nDramTotalPackets = voqManager->GetNDramTotalPackets(id);
    uint64_t nTotalBytes = voqManager->GetNTotalBytes(id);
    uint64_t nTotalPackets = voqManager->GetNTotalPackets(id);
    uint64_t nSramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
    uint64_t nDramBufferOccupy = voqManager->GetNDramBufferOccupy(id);
    uint64_t nTotalDroppedBytes = voqManager->GetNTotalDroppedBytes(id);
    uint64_t nTotalDroppedPackets = voqManager->GetNTotalDroppedPackets(id);
    uint64_t nSramUniqueDequeuedPackets = voqManager->GetNSramUniqueDequeuedPackets(id);
    uint64_t nDramUniqueDequeuedPackets = voqManager->GetNDramUniqueDequeuedPackets(id);
    uint64_t nUniqueDequeuedPackets = nSramUniqueDequeuedPackets + nDramUniqueDequeuedPackets;
    double sramUniqueDequeueProb =
        nUniqueDequeuedPackets > 0
            ? static_cast<double>(nSramUniqueDequeuedPackets) / nUniqueDequeuedPackets
            : 0.0;

    VirtualOutputQueue::State state = voqManager->GetState(id);

    uint32_t port = tm->MapVOQPort(id);
    uint32_t tc = tm->MapVOQTC(id);

    *stream->GetStream() << now.GetSeconds() << "," << port << "," << tc << "," << id << ","
                         << nSramTotalBytes << "," << nSramTotalPackets << "," << nSramBufferOccupy
                         << "," << nDramTotalBytes << "," << nDramTotalPackets << ","
                         << nDramBufferOccupy << "," << nTotalBytes << "," << nTotalPackets << ","
                         << nTotalDroppedBytes << "," << nTotalDroppedPackets << ","
                         << ((state == VirtualOutputQueue::State::STABLE) ? "stable" : "congest")
                         << "," << nSramUniqueDequeuedPackets << "," << nDramUniqueDequeuedPackets
                         << "," << sramUniqueDequeueProb << std::endl;
}

inline void
TraceMemoryRwComplete(uint64_t* pTotalBytes, uint64_t size)
{
    *pTotalBytes += size;
}

// Note that an event function has 6 arguments at most
inline void
TraceMemoryThroughput(Ptr<OutputStreamWrapper> stream,
                      uint64_t* pReadBytes,
                      uint64_t* pWriteBytes,
                      uint64_t prevReadBytes,
                      uint64_t prevWriteBytes,
                      Time measureWindow)
{
    if (*pReadBytes > prevReadBytes || *pWriteBytes > prevWriteBytes)
    {
        Time now = Simulator::Now();
        uint64_t readRate = (*pReadBytes - prevReadBytes) * 8L / measureWindow.GetSeconds();
        uint64_t writeRate = (*pWriteBytes - prevWriteBytes) * 8L / measureWindow.GetSeconds();
        *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
                             << readRate << "," << writeRate << "," << readRate + writeRate << ""
                             << std::endl;
    }
    Simulator::Schedule(measureWindow,
                        &TraceMemoryThroughput,
                        stream,
                        pReadBytes,
                        pWriteBytes,
                        *pReadBytes,
                        *pWriteBytes,
                        measureWindow);
}

inline void
TracePortTxComplete(Ptr<OutputStreamWrapper> stream,
                    uint64_t* pTotalBytes,
                    Ptr<const Packet> packet)
{
    uint64_t psize = packet->GetSize();

    *pTotalBytes += psize;

    *stream->GetStream() << Now().GetSeconds() << "," << psize << "," << packet->GetUid()
                         << std::endl;
}

inline void
TracePortTxCompleteWithPort(Ptr<OutputStreamWrapper> stream,
                            uint32_t port,
                            Ptr<const Packet> packet)
{
    *stream->GetStream() << Now().GetSeconds() << "," << port << "," << packet->GetSize() << ","
                         << packet->GetUid() << std::endl;
}

inline bool
ShouldTracePort(const std::vector<uint32_t>* tracePorts, uint32_t port)
{
    return tracePorts->empty() ||
           std::find(tracePorts->begin(), tracePorts->end(), port) != tracePorts->end();
}

inline void
TracePortThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* pTotalBytes, Time measureWindow)
{
    if (*pTotalBytes > 0)
    {
        Time now = Simulator::Now();
        uint64_t sendRate = *pTotalBytes * 8L / measureWindow.GetSeconds();
        *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
                             << sendRate << std::endl;
    }
    Simulator::Schedule(measureWindow, &TracePortThroughput, stream, pTotalBytes, measureWindow);
    *pTotalBytes = 0;
}

inline void
TracePacketReadDelay(Ptr<OutputStreamWrapper> stream,
                     Ptr<const QueueDiscItem> item,
                     Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    auto start = item->GetPacket()->GetReadStart().GetNanoSeconds();
    auto end = item->GetPacket()->GetReadEnd().GetNanoSeconds();
    auto queueEnd = item->GetPacket()->GetQueueEnd().GetNanoSeconds();
    auto depart = item->GetPacket()->GetDepart().GetNanoSeconds();
    auto arrive = item->GetPacket()->GetArrive().GetNanoSeconds();

    end = std::max(end, start);
    queueEnd = std::max(queueEnd, start);
    depart = std::max(depart, start);
    arrive = std::max(arrive, start);

    auto delay = end - start;
    auto queuing_delay = queueEnd - start;
    auto memory_delay = depart - arrive;
    auto actual_delay = depart - start;

    *stream->GetStream() << now.GetSeconds() << "," << port << "," << tc << "," << start << ","
                         << queueEnd << "," << arrive << "," << depart << "," << end << "," << delay
                         << "," << queuing_delay << "," << memory_delay << "," << actual_delay
                         << std::endl;
}

inline void
TracePacketArrival(Ptr<OutputStreamWrapper> stream,
                   Ptr<const QueueDiscItem> item,
                   AdmissionControl::AdmissionCheckResult result,
                   Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint64_t uid = item->GetPacket()->GetUid();
    uint64_t rank = item->GetPacket()->GetRank();

    *stream->GetStream() << now.GetSeconds() << "," << port << "," << tc << ","
                         << AdmissionControl::ToString(result) << "," << rank << "," << uid
                         << std::endl;
}

inline void
TraceDramScheduler(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    Ptr<DramRequestScheduler> scheduler = offChipBuffer->GetDramScheduler();

    uint64_t recvWriteBytes = scheduler->GetNTotalReceivedWriteBytes();
    uint64_t recvWritePackets = scheduler->GetNTotalReceivedWritePackets();
    uint64_t issuedWriteBytes = scheduler->GetNTotalIssuedWriteBytes();
    uint64_t issuedWritePackets = scheduler->GetNTotalIssuedWritePackets();
    uint64_t canceledWriteBytes = scheduler->GetNTotalCanceledWriteBytes();
    uint64_t canceledWritePackets = scheduler->GetNTotalCanceledWritePackets();

    uint64_t recvReadBytes = scheduler->GetNTotalReceivedReadBytes();
    uint64_t recvReadPackets = scheduler->GetNTotalReceivedReadPackets();
    uint64_t issuedReadBytes = scheduler->GetNTotalIssuedReadBytes();
    uint64_t issuedReadPackets = scheduler->GetNTotalIssuedReadPackets();
    uint64_t forwardReadBytes = scheduler->GetNTotalForwardReadBytes();
    uint64_t forwardReadPackets = scheduler->GetNTotalForwardReadPackets();

    *stream->GetStream() << now.GetSeconds() << "," << recvWriteBytes << "," << recvWritePackets
                         << "," << issuedWriteBytes << "," << issuedWritePackets << ","
                         << canceledWriteBytes << "," << canceledWritePackets << ","
                         << recvReadBytes << "," << recvReadPackets << "," << issuedReadBytes << ","
                         << issuedReadPackets << "," << forwardReadBytes << ","
                         << forwardReadPackets << std::endl;
}

inline void
TraceEgressBufferUsage(Ptr<OutputStreamWrapper> stream, uint32_t port, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<TrafficManager> tm = node->GetObject<TrafficManager>();
    Ptr<OutputQueueManager> oqManager = tm->GetOQManager(port);
    // std::cout << port << std::endl;
    NS_ASSERT_MSG(oqManager, "TraceEgressBufferUsage: can not get oq manager");

    uint64_t egressBufferOccupy = oqManager->GetEgressBufferOccupy();

    *stream->GetStream() << now.GetSeconds() << "," << port << "," << egressBufferOccupy
                         << std::endl;
}

inline void
TraceSelectedEgressBufferUsage(Ptr<OutputStreamWrapper> stream,
                               const std::vector<uint32_t>* tracePorts,
                               uint32_t port,
                               Ptr<const Node> node)
{
    if (!ShouldTracePort(tracePorts, port))
    {
        return;
    }
    TraceEgressBufferUsage(stream, port, node);
}

} // namespace ns3

#endif
