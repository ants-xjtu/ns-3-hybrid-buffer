#ifndef HYBRID_BUFFER_STAR_SIMULATION_BASE_H
#define HYBRID_BUFFER_STAR_SIMULATION_BASE_H

#include "sim-helper.h"

#include <cstdint>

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
                        Time recvLinkDelay,
                        DataRate sendLinkCapacity,
                        Time sendLinkDelay);

    void CreateTopology() override;
    // void SetupConfig(const std::string& config_path) override;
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

    void EnableWBufferThroughputTracing(Time measureWindow = MilliSeconds(1));

    void EnableSramThroughputTracing(Time measureWindow = MilliSeconds(1));

    void EnableSramBufferUsageTracing();

    void EnableDramBufferUsageTracing();

    void EnableWriteBufferUsageTracing();

    void EnableVOQUsageTracing();

    void EnablePortThroughputTracing(Time measureWindow = MicroSeconds(1));

    Ptr<Node> GetHostNode(uint32_t i) const;

    Ptr<NetDevice> GetHostDevice(uint32_t i) const;

    void SetRouterConfig(SwitchMmu::RouterConfig& routerConfig);

    const SwitchMmu::RouterConfig& GetRouterConfig() const;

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

    void SetAdmissionPolicy(SwitchMmu::AdmissionPolicy policy);

    SwitchMmu::AdmissionPolicy GetAdmissionPolicy() const;

    void SetEvictionPolicy(SwitchMmu::EvictionPolicy policy);

    SwitchMmu::EvictionPolicy GetEvictionPolicy() const;

  protected:
    // topology parameters
    uint32_t m_nHost;                           //!< Number of host nodes (router ports)

    DataRate m_routerRecvLinkCapacity;          //!< Link capacity between the hub node and each receiver node
    Time m_routerRecvLinkDelay;                 //!< Link delay between the hub node and each receiver node
    DataRate m_routerSendLinkCapacity;          //!< Link capacity between the hub node and each receiver node
    Time m_routerSendLinkDelay;                 //!< Link delay between the hub node and each receiver node

    Ptr<Node> m_router;                         //!< Router node
    NetDeviceContainer m_routerDevices;         //!< Router node NetDevices
    NodeContainer m_host;                       //!< Host nodes
    NetDeviceContainer m_hostDevices;           //!< Host nodes NetDevices
    Ipv4InterfaceContainer m_routerInterfaces;  //!< IPv4 hub interfaces
    Ipv4InterfaceContainer m_hostInterfaces;    //!< IPv4 spoke nodes interfaces

    Ptr<SwitchSimulatorImpl> m_starSim;         //! < Ns3 simulator for star topology 

    ObjectFactory m_routerQdiscFactory;
    ObjectFactory m_simulatorFactory;

    SwitchMmu::RouterConfig m_routerConfig;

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
};

} // namespace hb

typedef enum
{
    PacketRead = 0,
    PacketReadWCache = 1,
    PacketWrite = 2
} RwType;

// inline void
// TraceOffChipBufferRwComplete(uint64_t* pTotalBytes,
//                              std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                              RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
//     Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t opsize = contiguous->GetDramOpsize();

//     *pTotalBytes += opsize;
//     (*qTotalBytes)[port][priority][qIndex] += opsize;
// }

// inline void
// TraceWCacheRwComplete(uint64_t* pTotalBytes,
//                       std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                       RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
//     Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
//     uint32_t opsize = contiguous->GetDramOpsize();

//     if (type == PacketWrite)
//     {
//         *pTotalBytes += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//         (*qTotalBytes)[port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//     }
//     else if (type == PacketRead)
//     {
//         *pTotalBytes += opsize;
//         (*qTotalBytes)[port][priority][qIndex] += opsize;
//     }
// }

inline void
TraceSramRwComplete(uint64_t* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    // For Sram it read and write in a unit of Packet.
    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t sramBufferSize = onChipBuffer->GetOnChipBufferSize();
    uint64_t sramBufferOccupy = packet->GetSramBufferOccupy();

    *pTotalBytes += (sramBufferSize * sramBufferOccupy);
}

inline void
TraceWBufferRwComplete(uint64_t* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    // For Sram it read and write in a unit of Packet.
    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t sramBufferSize = onChipBuffer->GetOnChipBufferSize();
    uint64_t sramBufferOccupy = packet->GetSramBufferOccupy();

    *pTotalBytes += (sramBufferSize * sramBufferOccupy);
}

inline void
TraceDramRwComplete(uint64_t* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    // For Sram it read and write in a unit of Packet.
    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t sramBufferSize = onChipBuffer->GetOnChipBufferSize();
    uint64_t sramBufferOccupy = packet->GetSramBufferOccupy();

    *pTotalBytes += (sramBufferSize * sramBufferOccupy);
}


inline void
TraceSramBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t nFreeSramBuffer = onChipBuffer->GetNFreeOnChipBuffer();
    uint64_t nAllocatedSramBuffer = onChipBuffer->GetNAllocatedOnChipBuffer();
    uint64_t nSramBufferSize = onChipBuffer->GetOnChipBufferSize();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeSramBuffer << ","
        << nAllocatedSramBuffer << "," 
        << nSramBufferSize << ","
        << std::endl;
}

inline void
TraceWriteBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeWriteBuffer = offChipBuffer->GetNFreeWriteBuffer();
    uint64_t nAllocatedWriteBuffer = offChipBuffer->GetNAllocatedWriteBuffer();
    uint64_t nWriteBufferSize = offChipBuffer->GetWriteBufferSize();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeWriteBuffer << ","
        << nAllocatedWriteBuffer << "," 
        << nWriteBufferSize << ","
        << std::endl;
}

inline void
TraceDramBufferUsage(Ptr<OutputStreamWrapper> stream, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeDramBuffer = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t nAllocatedDramBuffer = offChipBuffer->GetNAllocatedOffChipBuffer();
    uint64_t nDramBufferSize = offChipBuffer->GetOffChipBufferSize();
    
    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeDramBuffer << ","
        << nAllocatedDramBuffer << "," 
        << nDramBufferSize << ","
        << std::endl;
}

inline void
TraceGlobalStats(Ptr<OutputStreamWrapper> stream,
                Ptr<const Packet> packet, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    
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
        << nTotalDroppedPackets << ","
        << std::endl;
}

inline void
TraceVOQUsage(Ptr<OutputStreamWrapper> stream,
                Ptr<const Packet> packet, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();
    
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t prio = packet->GetMmuUsedPriority();
    
    // acquire voq statics
    uint64_t nSramTotalBytes = voqManager->GetNSramTotalBytes(port, prio);
    uint64_t nDramTotalBytes = voqManager->GetNDramTotalBytes(port, prio);
    uint64_t nTotalBytes = voqManager->GetNTotalBytes(port, prio);
    uint64_t nSramBufferOccupy = voqManager->GetNSramBufferOccupy(port, prio);
    uint64_t nDramBufferOccupy = voqManager->GetNDramBufferOccupy(port, prio);
    uint64_t nTotalDroppedBytes = voqManager->GetNTotalDroppedBytes(port, prio);
    uint64_t nTotalDroppedPackets = voqManager->GetNTotalDroppedPackets(port, prio);

    *stream->GetStream() 
        << now.GetSeconds() << "," 
        << port << "," 
        << prio << ","
        << nSramTotalBytes << ","
        << nDramTotalBytes << ","
        << nSramBufferOccupy << ","
        << nDramBufferOccupy << ","
        << nTotalBytes << ","
        << nTotalDroppedBytes << ","
        << nTotalDroppedPackets << ","
        << std::endl;
}

// inline void
// TraceWCacheBufferUsage(Ptr<OutputStreamWrapper> stream, 
//                        std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                        RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
//     Time now = bufferPool->GetCurrentTime();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t opsize = bufferPool->GetDramOpsize();
//     uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

//     if (type == PacketWrite)
//     {
//         (*qTotalBytes)[port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[port][priority][qIndex] -= opsize;
//     }
//     else if (type == PacketReadWCache)
//     {
//         (*qTotalBytes)[port][priority][qIndex] -= opsize;
//     }

//     *stream->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[port][priority][qIndex]
//                          << std::endl;
// }

// inline void
// TraceSramBufferUsage(Ptr<OutputStreamWrapper> stream,
//                      std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                      RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Time now = Simulator::Now();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t psize = packet->GetSize();

//     if (type == PacketWrite)
//     {
//         (*qTotalBytes)[port][priority][qIndex] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[port][priority][qIndex] -= psize;
//     }

//     *stream->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[port][priority][qIndex]
//                          << std::endl;
// }

// inline void
// TraceHbmBufferUsage(Ptr<OutputStreamWrapper> stream,
//                     std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                     RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
//     Time now = bufferPool->GetCurrentTime();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t opsize = bufferPool->GetDramOpsize();
//     uint64_t dramUsed = bufferPool->GetDramSize() - bufferPool->GetDramRemain();

//     if (type == PacketWrite)
//     {
//         (*qTotalBytes)[port][priority][qIndex] += opsize;
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[port][priority][qIndex] -= opsize;
//     }

//     //double utilize = qTotalBytes[port][priority][qIndex] / (double) dramUsed;

//     *stream->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[port][priority][qIndex] << ","
//                          << dramUsed << ","
//                          << std::endl;
// }

// Note that an event function has 6 arguments at most
inline void
TraceThroughput(Ptr<OutputStreamWrapper> stream,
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
                             << readRate << "," << writeRate << std::endl;
    }
    Simulator::Schedule(measureWindow,
                        &TraceThroughput,
                        stream,
                        pReadBytes,
                        pWriteBytes,
                        *pReadBytes,
                        *pWriteBytes,
                        measureWindow);
}

// Note that an event function has 6 arguments at most
// inline void
// TraceQueueBufferThroughput(Ptr<OutputStreamWrapper> stream,
//                            uint64_t* pBytes,
//                            uint64_t prevBytes,
//                            uint32_t pri,
//                            uint32_t queue,
//                            Time measureWindow)
// {
//     if (*pBytes > prevBytes)
//     {
//         Time now = Simulator::Now();
//         uint64_t Rate = (*pBytes - prevBytes) * 8L / measureWindow.GetSeconds();
//         *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
//                              << pri << "," << queue << ","
//                              << Rate << std::endl;
//     }
//     Simulator::Schedule(measureWindow,
//                         &TraceQueueBufferThroughput,
//                         stream,
//                         pBytes,
//                         *pBytes,
//                         pri,
//                         queue,
//                         measureWindow);
// }

// inline void
// TraceMmuDecision(Ptr<OutputStreamWrapper> stream,
//                  Ptr<const Packet> packet,
//                  uint32_t result, Ptr<const Node> node)
// {
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Time now = Simulator::Now();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t sqId = packet->GetMmuUsedSqId();
//     uint64_t qTotalRcvd = mmu->GetQueueTotalReceived(port, priority, qIndex);
//     uint64_t qMaxUsed = mmu->GetQueueMaxUsedBuffer(port, priority, qIndex);
//     uint64_t qSize = mmu->GetQueueUsedBuffer(port, priority, qIndex);
//     *stream->GetStream() << now.GetSeconds() << "," << port << "," << sqId << "," << priority << "," << qIndex
//                          << "," << result << "," << qTotalRcvd << "," << qMaxUsed << "," << qSize << std::endl;
// }

inline void
TracePortTxComplete(std::vector<uint64_t>* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    uint32_t psize = packet->GetSize();
    uint32_t port = packet->GetMmuUsedPort();
    (*pTotalBytes)[port] += psize;
}

// inline void
// TraceQueueTxComplete(std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                      Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     uint32_t psize = packet->GetSize();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     (*qTotalBytes)[port][priority][qIndex] += psize;
// }

// inline void
// TraceSqTxComplete(std::vector<std::vector<uint64_t>>* qTotalBytes,
//                   Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     uint32_t psize = packet->GetSize();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t sq = packet->GetMmuUsedSqId();
//     (*qTotalBytes)[port][sq] += psize;
// }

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

// inline void
// TraceSqThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* pTotalBytes, Time measureWindow)
// {
//     if (*pTotalBytes > 0)
//     {
//         Time now = Simulator::Now();
//         uint64_t sendRate = *pTotalBytes * 8L / measureWindow.GetSeconds();
//         *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
//                              << sendRate << std::endl;
//     }
//     Simulator::Schedule(measureWindow, &TraceSqThroughput, stream, pTotalBytes, measureWindow);
//     *pTotalBytes = 0;
// }

// inline void
// TraceQueueThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* qTotalBytes, Time measureWindow)
// {
//     if (*qTotalBytes > 0)
//     {
//         Time now = Simulator::Now();
//         uint64_t sendRate = *qTotalBytes * 8L / measureWindow.GetSeconds();
//         *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
//                              << sendRate << std::endl;
//     }
//     Simulator::Schedule(measureWindow, &TraceQueueThroughput, stream, qTotalBytes, measureWindow);
//    *qTotalBytes = 0;
// }

// inline void
// TracePacketReadComplete(Ptr<OutputStreamWrapper> stream, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Time now = Simulator::Now();
//     uint64_t diff = packet->GetReadEnd() - packet->GetActualReadEnd();
//     uint64_t actual_delay = packet->GetActualReadEnd() - packet->GetReadStart();
    
//     if (packet->GetReadDelay() != 0) {
//         *stream->GetStream() << now.GetSeconds()  << "," << packet->GetUid() << "," << packet->GetReadStart() << "," << packet->GetReadEnd() 
//         << "," << packet->GetReadDelay() << "," << packet->GetActualReadEnd() << "," << diff
// << "," << actual_delay << std::endl;
//     }
// }

// inline void
// TraceSingleReadRequestComplete(Ptr<OutputStreamWrapper> stream, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     Time now = Simulator::Now();
    
//     if (packet->GetPerReqDelay().size() != 0 && packet->GetReadDelay() != 0) {
//         *stream->GetStream() << now.GetSeconds()  << "," << packet->GetUid() << "," <<
//         packet->GetReadStart() << ",[";
//         for (size_t i = 0; i < packet->GetPerReqDelay().size(); i++) {
//             *stream->GetStream() << (packet->GetPerReqDelay())[i] << ",";
//         }
//         *stream->GetStream() << "]" <<std::endl;
//     }
// }

// inline void
// TraceDramRowBuffer(Ptr<OutputStreamWrapper> stream, Ptr<const SwitchMmu> mmu, Time measureWindow)
// {
//     Time now = Simulator::Now();
//     Ptr<MemorySystem> mem = mmu->GetMemorySystem();
//     auto row_read_miss = mem->GetRowReadMissTimes();
//     auto row_read_access = mem->GetRowReadAccessTimes();
//     auto row_write_miss = mem->GetRowWriteMissTimes();
//     auto row_write_access = mem->GetRowWriteAccessTimes();

//     for (size_t i = 0; i < row_read_miss.size(); i++) {
//         if (row_read_access[i] != 0 || row_write_access[i] != 0)
//         {
//             *stream->GetStream() << now.GetSeconds() << "," << "controller" << i << "," << row_read_miss[i]
//             << "," << row_read_access[i] << "," << row_write_miss[i] << "," << row_write_access[i]
//             << "," << (double)row_read_miss[i] / row_read_access[i] << "," << (double)row_write_miss[i] / row_write_access[i] <<
//             "," << ((double)row_read_miss[i] + row_write_miss[i]) / ((double)row_read_access[i] + row_write_access[i]) << std::endl;
//         }
//     }

//     Simulator::Schedule(measureWindow, &TraceDramRowBuffer, stream, mmu, measureWindow);
// }

} // namespace ns3

#endif
