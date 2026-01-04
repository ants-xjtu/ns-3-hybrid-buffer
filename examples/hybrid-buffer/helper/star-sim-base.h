#ifndef HYBRID_BUFFER_STAR_SIMULATION_BASE_H
#define HYBRID_BUFFER_STAR_SIMULATION_BASE_H

#include "sim-helper.h"

#include <algorithm>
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
        ConfigTopology(3, DataRate("40Gbps"), MicroSeconds(100));
    }

    void ConfigTopology(uint32_t numSpokes, DataRate linkCapacity, Time linkDelay);

    void ConfigTopology(uint32_t numSpokes,
                        uint32_t numReceivers,
                        DataRate recvLinkCapacity,
                        Time recvLinkDelay,
                        DataRate sendLinkCapacity,
                        Time sendLinkDelay);

    void CreateTopology() override;
    void SetupConfig(const std::string& config_path) override;
    void SetupHostQueueDisc() override;
    void SetupRouterQueueDisc() override;
    void SetupSimulator() override;
    void AttachMemorySystem() override;
    void SetupSwitch() override;

    void TraceSocket() override;
    void TraceMmu() override;
    void TraceOffChipBuffer() override;
    void TraceOnChipBuffer() override;
    void TracePort() override;

    void Finish() override;    

    Time GetRtt() override
    {
        return 2 * (m_recvLinkDelay + m_sendLinkDelay);
    }

    uint64_t GetBdp() override
    {
        DataRate bottleLinkCapacity = std::min(m_recvLinkCapacity, m_sendLinkCapacity);
        return static_cast<uint64_t>(bottleLinkCapacity * GetRtt() / 8);
    }

    void EnableHbmThroughputTracing(Time measureWindow = MicroSeconds(10))
    {
        m_enableHbmThroughputTracing = true;
        m_hbmThroughputMeasureWindow = measureWindow;
    }

    void EnableWBufferThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableWBufferThroughputTracing = true;
        m_wbufferThroughputMeasureWindow = measureWindow;
    }

    void EnableSramThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableSramThroughputTracing = true;
        m_sramThroughputMeasureWindow = measureWindow;
    }

    void EnableSramBufferUsageTracing()
    {
        m_enableSramBufferUsageTracing = true;
    }

    void EnableDramBufferUsageTracing()
    {
        m_enableDramBufferUsageTracing = true;
    }

    void EnableWriteBufferUsageTracing()
    {
        m_enableWriteBufferUsageTracing = true;
    }

    void EnableVOQUsageTracing()
    {
        m_enableVOQUsageTracing = true;
    }

    void EnablePortThroughputTracing(Time measureWindow = MicroSeconds(1))
    {
        m_enablePortThroughputTracing = true;
        m_portThroughputMeasureWindow = measureWindow;
    }

    Ptr<Node> GetSpokeNode(uint32_t i)
    {
        return m_spokes.Get(i);
    }

    Ptr<NetDevice> GetSpokeDevice(uint32_t i)
    {
        return m_spokeDevices.Get(i);
    }

  protected:
    // topology parameters
    uint32_t m_nSpokes;                         //!< Number of spoke nodes
    uint32_t m_nReceivers;                      //!< Number of receivers (the first m_nReceivers spoke nodes are
                                                //!< receivers and others are senders)
    DataRate m_recvLinkCapacity;                //!< Link capacity between the hub node and each receiver node
    Time m_recvLinkDelay;                       //!< Link delay between the hub node and each receiver node
    DataRate m_sendLinkCapacity;                //!< Link capacity between the hub node and each receiver node
    Time m_sendLinkDelay;                       //!< Link delay between the hub node and each receiver node

    Ptr<Node> m_hub;                            //!< Hub node
    NetDeviceContainer m_hubDevices;            //!< Hub node NetDevices
    NodeContainer m_spokes;                     //!< Spoke nodes
    NetDeviceContainer m_spokeDevices;          //!< Spoke nodes NetDevices
    Ipv4InterfaceContainer m_hubInterfaces;     //!< IPv4 hub interfaces
    Ipv4InterfaceContainer m_spokeInterfaces;   //!< IPv4 spoke nodes interfaces

    Ptr<SwitchSimulatorImpl> m_switch_star_sim;

    ObjectFactory m_routerQdiscFactory;

    ObjectFactory m_simulatorFactory; 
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
        << nDramBufferedBytes << ","
        << nTotalBufferedBytes << ","
        << nSramBufferedPackets << ","
        << nDramBufferedPackets << ","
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
        << nTotalBytes << ","
        << nSramBufferOccupy << ","
        << nDramBufferOccupy << ","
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
inline void
TraceQueueBufferThroughput(Ptr<OutputStreamWrapper> stream,
                           uint64_t* pBytes,
                           uint64_t prevBytes,
                           uint32_t pri,
                           uint32_t queue,
                           Time measureWindow)
{
    if (*pBytes > prevBytes)
    {
        Time now = Simulator::Now();
        uint64_t Rate = (*pBytes - prevBytes) * 8L / measureWindow.GetSeconds();
        *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
                             << pri << "," << queue << ","
                             << Rate << std::endl;
    }
    Simulator::Schedule(measureWindow,
                        &TraceQueueBufferThroughput,
                        stream,
                        pBytes,
                        *pBytes,
                        pri,
                        queue,
                        measureWindow);
}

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
