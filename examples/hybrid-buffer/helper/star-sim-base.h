#ifndef HYBRID_BUFFER_STAR_SIMULATION_BASE_H
#define HYBRID_BUFFER_STAR_SIMULATION_BASE_H

#include "sim-helper.h"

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
    void TraceMmu() override;
    void TraceOffChipBuffer() override;
    void TraceOnChipBuffer() override;
    void TracePort() override;

    void Finish() override;    

    Time GetRtt() override;

    uint64_t GetBdp() override;

    void EnableHbmThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableWBufferThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableSramThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableSramBufferUsageTracing();

    void EnableDramBufferUsageTracing();

    void EnableWriteBufferUsageTracing();

    void EnableVOQUsageTracing();

    void EnableGlobalStatsTracing();

    void EnablePortThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnablePacketReadLatencyTracing();

    void EnableAverageVOQUsageTracing();

    void EnablePacketArrivalTracing();

    void EnableDramSchedulerTracing();

    Ptr<Node> GetHostNode(uint32_t i) const;

    Ptr<NetDevice> GetHostDevice(uint32_t i) const;

    void SetRouterConfig(TrafficManager::RouterConfig& routerConfig);

    const TrafficManager::RouterConfig& GetRouterConfig() const;

    void SetNPort(uint32_t nPort);

    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);

    uint32_t GetNPriority() const;

    void SetSramBufferSize(uint64_t sramBufferSize);

    uint64_t GetSramBufferSize() const;

    void SetSramBufferNum(uint64_t sramBufferNum);

    uint64_t GetSramBufferNum() const;

    void SetDramBufferSize(uint64_t dramBufferSize);

    uint64_t GetDramBufferSize() const;

    void SetDramBufferNum(uint64_t dramBufferNum);

    uint64_t GetDramBufferNum() const;

    void SetWriteBufferSize(uint64_t writeBufferSize);

    uint64_t GetWriteBufferSize() const;

    void SetWriteBufferNum(uint64_t writeBufferNum);

    uint64_t GetWriteBufferNum() const;

    void SetDramAtomicOpsize(uint32_t dramAtomicOpsize);

    uint32_t GetDramAtomicOpsize() const;

    void SetNDramChannel(uint32_t nDramChannel);

    uint32_t GetNDramChannel() const;

    void SetDramConfigPath(std::string& configPath);

    const std::string& GetDramConfigPath() const;

    void SetPrefetchBufferSize(QueueSize size);

    QueueSize GetPrefetchBufferSize() const;

    void SetAdmissionPolicy(TrafficManager::AdmissionPolicy policy);

    TrafficManager::AdmissionPolicy GetAdmissionPolicy() const;

    void SetEvictionPolicy(TrafficManager::EvictionPolicy policy);

    TrafficManager::EvictionPolicy GetEvictionPolicy() const;

    void SetQueueType(VirtualOutputQueueManager::QueueType type);

    VirtualOutputQueueManager::QueueType GetQueueType() const;

    void AddProtectedQueue(uint32_t port, uint32_t prio);

  protected:
    // topology parameters
    uint32_t m_nHost;                           //!< Number of host nodes (router ports)

    DataRate m_routerRecvLinkCapacity;          //!< Link capacity between the hub node and each receiver node
    DataRate m_routerSendLinkCapacity;          //!< Link capacity between the hub node and each receiver node
    Time m_linkDelay;

    Ptr<Node> m_router;                         //!< Router node
    NetDeviceContainer m_routerDevices;         //!< Router node NetDevices
    NodeContainer m_host;                       //!< Host nodes
    NetDeviceContainer m_hostDevices;           //!< Host nodes NetDevices
    Ipv4InterfaceContainer m_routerInterfaces;  //!< IPv4 hub interfaces
    Ipv4InterfaceContainer m_hostInterfaces;    //!< IPv4 spoke nodes interfaces

    Ptr<SwitchSimulatorImpl> m_starSim;         //! < Ns3 simulator for star topology 

    ObjectFactory m_routerQdiscFactory;
    ObjectFactory m_simulatorFactory;

    TrafficManager::RouterConfig m_routerConfig;

    std::vector<uint16_t> m_listenPorts;

    // Tracing
    // Throughput
    bool m_enableHbmThroughputTracing;
    bool m_enableWBufferThroughputTracing;
    bool m_enableSramThroughputTracing;
    bool m_enablePortThroughputTracing;
    // statistics in one window
    uint64_t m_hbmReadBytes;
    uint64_t m_hbmWriteBytes;
    uint64_t m_wbufferReadBytes;
    uint64_t m_wbufferWriteBytes;
    uint64_t m_sramReadBytes;
    uint64_t m_sramWriteBytes;
    std::vector<uint64_t> m_portSendBytes;
    // window
    Time m_hbmThroughputMeasureWindow;
    Time m_wbufferThroughputMeasureWindow;
    Time m_sramThroughputMeasureWindow;
    Time m_portThroughputMeasureWindow;
    // statistics
    bool m_enableSramBufferUsageTracing;
    bool m_enableWriteBufferUsageTracing;
    bool m_enableDramBufferUsageTracing;
    bool m_enableGlobalStatsTracing; // global statistics
    bool m_enableVOQUsageTracing;
    bool m_enablePacketReadLatencyTracing;
    bool m_enablePacketArrivalTracing;
    bool m_enableAverageVOQUsageTracing;
    bool m_enableDramSchedulerTracing;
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
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeSramBuffer << ","
        << nFreeSramBuffer * sramBufferSize << "," 
        << nAllocatedSramBuffer << ","
        << nAllocatedSramBuffer * sramBufferSize
        << std::endl;
}

inline void
TraceWriteBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeWriteBuffer = offChipBuffer->GetNFreeWriteBuffer();
    uint64_t nAllocatedWriteBuffer = offChipBuffer->GetNAllocatedWriteBuffer();
    uint64_t writeBufferSize = offChipBuffer->GetWriteBufferSize();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeWriteBuffer << ","
        << nFreeWriteBuffer * writeBufferSize << ","
        << nAllocatedWriteBuffer << ","
        << nAllocatedWriteBuffer * writeBufferSize
        << std::endl;
}

inline void
TraceDramBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeDramBuffer = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t nAllocatedDramBuffer = offChipBuffer->GetNAllocatedOffChipBuffer();
    uint64_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeDramBuffer << ","
        << nFreeDramBuffer * dramBufferSize << ","
        << nAllocatedDramBuffer << "," 
        << nAllocatedDramBuffer * dramBufferSize
        << std::endl;
}

inline void
TraceGlobalStats(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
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

    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nSramBufferedBytes << ","
        << nSramBufferedPackets << ","
        << nDramBufferedBytes << ","
        << nDramBufferedPackets << ","
        << nTotalBufferedBytes << ","
        << nTotalBufferedPackets << ","
        << nTotalDroppedBytes << ","
        << nTotalDroppedPackets
        << std::endl;
}

inline void
TraceVOQUsage(Ptr<OutputStreamWrapper> stream, uint32_t port, uint32_t prio, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();
    
    // acquire voq statics
    uint64_t nSramTotalBytes = voqManager->GetNSramTotalBytes(port, prio);
    uint64_t nDramTotalBytes = voqManager->GetNDramTotalBytes(port, prio);
    uint64_t nTotalBytes = voqManager->GetNTotalBytes(port, prio);
    uint64_t nSramBufferOccupy = voqManager->GetNSramBufferOccupy(port, prio);
    uint64_t nDramBufferOccupy = voqManager->GetNDramBufferOccupy(port, prio);
    uint64_t nTotalDroppedBytes = voqManager->GetNTotalDroppedBytes(port, prio);
    uint64_t nTotalDroppedPackets = voqManager->GetNTotalDroppedPackets(port, prio);
    int state = voqManager->GetState(port, prio);

    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << port << "," 
        << prio << ","
        << nSramTotalBytes << ","
        << nSramBufferOccupy << ","
        << nDramTotalBytes << ","
        << nDramBufferOccupy << ","
        << nTotalBytes << ","
        << nTotalDroppedBytes << ","
        << nTotalDroppedPackets << ","
        << state
        << std::endl;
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
                             << readRate << "," << writeRate << "," << readRate + writeRate << "" << std::endl;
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
TracePortTxComplete(std::vector<uint64_t>* pTotalBytes, Ptr<const Packet> packet)
{
    uint32_t port = packet->GetMmuUsedPort();
    uint64_t psize = packet->GetSize();

    (*pTotalBytes)[port] += psize;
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
TracePacketReadDelay(Ptr<OutputStreamWrapper> stream, Ptr<const QueueDiscItem> item, Ptr<const Node> node)
{
    Time now = Simulator::Now();
 
    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t prio = item->GetPacket()->GetMmuUsedPriority();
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

    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << port << "," 
        << prio << ","
        << start << ","
        << queueEnd << ","
        << arrive << ","
        << depart << ","
        << end << ","
        << delay << ","
        << queuing_delay << ","
        << memory_delay << ","
        << actual_delay
        << std::endl;
}

inline void
TracePacketArrival(Ptr<OutputStreamWrapper> stream, Ptr<const QueueDiscItem> item, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();

    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t prio = item->GetPacket()->GetMmuUsedPriority();
    uint32_t bm_result = item->GetPacket()->GetLocation();
    uint64_t uid = item->GetPacket()->GetUid();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << port << "," 
        << prio << ","
        << bm_result << ","
        << uid
        << std::endl;
}

inline void
TraceDramScheduler(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    Ptr<DramRequestScheduler> scheduler = offChipBuffer->GetDramScheduler();
    
    uint64_t recvWriteBytes = scheduler->GetStats().GetNTotalReceivedWriteBytes();
    uint64_t recvWritePackets = scheduler->GetStats().GetNTotalReceivedWritePackets();
    uint64_t issuedWriteBytes = scheduler->GetStats().GetNTotalIssuedWriteBytes();
    uint64_t issuedWritePackets = scheduler->GetStats().GetNTotalIssuedWritePackets();
    uint64_t canceledWriteBytes = scheduler->GetStats().GetNTotalCanceledWriteBytes();
    uint64_t canceledWritePackets = scheduler->GetStats().GetNTotalCanceledWritePackets();
    
    uint64_t recvReadBytes = scheduler->GetStats().GetNTotalReceivedReadBytes();
    uint64_t recvReadPackets = scheduler->GetStats().GetNTotalReceivedReadPackets();
    uint64_t issuedReadBytes = scheduler->GetStats().GetNTotalIssuedReadBytes();
    uint64_t issuedReadPackets = scheduler->GetStats().GetNTotalIssuedReadPackets();
    uint64_t forwardReadBytes = scheduler->GetStats().GetNTotalForwardReadBytes();
    uint64_t forwardReadPackets = scheduler->GetStats().GetNTotalForwardReadPackets();

    *stream->GetStream()
        << now.GetSeconds() << ","
        << recvWriteBytes << ","
        << recvWritePackets << ","
        << issuedWriteBytes << ","
        << issuedWritePackets << ","
        << canceledWriteBytes << ","
        << canceledWritePackets << ","
        << recvReadBytes << ","
        << recvReadPackets << ","
        << issuedReadBytes << ","
        << issuedReadPackets << ","
        << forwardReadBytes << ","
        << forwardReadPackets
        << std::endl;
}

} // namespace ns3

#endif
