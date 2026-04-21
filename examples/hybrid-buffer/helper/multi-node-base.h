#ifndef HYBRID_BUFFER_MULTIPLE_NODE_BASE_H
#define HYBRID_BUFFER_MULTIPLE_NODE_BASE_H

#include "sim-helper.h"

#include <algorithm>

namespace ns3
{

namespace hb
{

class MultiNodeBase : public SimHelper
{
  public:
    MultiNodeBase(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~MultiNodeBase() override;

    void SetupSimulator() override;

    void EnableHbmThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableWBufferThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableSramThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnablePortThroughputTracing(Time measureWindow = MicroSeconds(10));

    void EnableSramBufferUsageTracing();

    void EnableDramBufferUsageTracing();

    void EnableWriteBufferUsageTracing();

    void EnableVOQUsageTracing();

    void EnableGlobalStatsTracing();

    void EnablePacketArrivalTracing();

    void EnablePacketReadLatencyTracing();
    
  protected:
    ObjectFactory m_simulatorFactory;
    Ptr<MultiNodeSimulatorImpl> m_multiNodeSim;    

    // Tracing
    // Throughput
    bool m_enableHbmThroughputTracing;
    bool m_enableWBufferThroughputTracing;
    bool m_enableSramThroughputTracing;
    bool m_enablePortThroughputTracing;
    // statistics in one window
    std::vector<uint64_t> m_hbmReadBytes;
    std::vector<uint64_t> m_hbmWriteBytes;
    std::vector<uint64_t> m_wbufferReadBytes;
    std::vector<uint64_t> m_wbufferWriteBytes;
    std::vector<uint64_t> m_sramReadBytes;
    std::vector<uint64_t> m_sramWriteBytes;
    std::vector<std::vector<uint64_t>> m_portSendBytes;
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
    bool m_enablePacketArrivalTracing;
    bool m_enablePacketReadLatencyTracing;
};

} // namespace hb

typedef enum
{
    PacketRead = 0,
    PacketReadWCache = 1,
    PacketWrite = 2
} RwType;

inline void
TraceSramBufferUsage(std::vector<Ptr<OutputStreamWrapper>> streams, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t id = node->GetId();
    Ptr<OnChipBuffer> onChipBuffer = node->GetObject<OnChipBuffer>();
    uint64_t nFreeSramBuffer = onChipBuffer->GetNFreeOnChipBuffer();
    uint64_t nAllocatedSramBuffer = onChipBuffer->GetNAllocatedOnChipBuffer();
    uint64_t sramBufferSize = onChipBuffer->GetOnChipBufferSize();
    
    *(streams[id])->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeSramBuffer << ","
        << nFreeSramBuffer * sramBufferSize << "," 
        << nAllocatedSramBuffer << ","
        << nAllocatedSramBuffer * sramBufferSize
        << std::endl;
}

inline void
TraceWriteBufferUsage(std::vector<Ptr<OutputStreamWrapper>> streams, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t id = node->GetId();
    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeWriteBuffer = offChipBuffer->GetNFreeWcacheCunck();
    uint64_t nAllocatedWriteBuffer = offChipBuffer->GetNAllocatedWcacheChunck();
    uint64_t writeBufferSize = offChipBuffer->GetWcacheChunckSize();
    
    *(streams[id])->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeWriteBuffer << ","
        << nFreeWriteBuffer * writeBufferSize << ","
        << nAllocatedWriteBuffer << ","
        << nAllocatedWriteBuffer * writeBufferSize
        << std::endl;
}

inline void
TraceDramBufferUsage(std::vector<Ptr<OutputStreamWrapper>> streams, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t id = node->GetId();
    Ptr<OffChipBuffer> offChipBuffer = node->GetObject<OffChipBuffer>();
    uint64_t nFreeDramBuffer = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t nAllocatedDramBuffer = offChipBuffer->GetNAllocatedOffChipBuffer();
    uint64_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();
    
    *(streams[id])->GetStream() 
        << now.GetSeconds() << "," 
        << nFreeDramBuffer << ","
        << nFreeDramBuffer * dramBufferSize << ","
        << nAllocatedDramBuffer << "," 
        << nAllocatedDramBuffer * dramBufferSize
        << std::endl;
}

inline void
TraceGlobalStats(std::vector<Ptr<OutputStreamWrapper>> streams, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<TrafficManager> mmu = node->GetObject<TrafficManager>();
    uint32_t id = node->GetId();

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

    *(streams[id])->GetStream() 
        << now.GetSeconds() << "," 
        << nSramBufferedBytes << ","
        << nSramBufferedPackets << ","
        << nDramBufferedBytes << ","
        << nDramBufferedPackets << ","
        << nTotalBufferedBytes << ","
        << nTotalBufferedPackets << ","
        << nTotalDroppedBytes << ","
        << nTotalDroppedPackets << ","
        << nSramDroppedPackets << ","
        << nSramDroppedBytes << ","
        << nDramDroppedPackets << ","
        << nDramDroppedBytes << ","
        << nAqmDroppedPackets << ","
        << nAqmDroppedBytes
        << std::endl;
}

inline void
TraceVOQUsage(std::vector<Ptr<OutputStreamWrapper>> streams, uint32_t port, uint32_t prio, Ptr<const Node> node)
{
    Time now = Simulator::Now();
    Ptr<VirtualOutputQueueManager> voqManager = node->GetObject<VirtualOutputQueueManager>();
    uint32_t id = node->GetId();
    uint32_t voqId = port * TrafficManager::MAX_TC_NUM + prio;

    // acquire voq statics
    uint64_t nSramTotalBytes = voqManager->GetNSramTotalBytes(voqId);
    uint64_t nDramTotalBytes = voqManager->GetNDramTotalBytes(voqId);
    uint64_t nTotalBytes = voqManager->GetNTotalBytes(voqId);
    uint64_t nSramBufferOccupy = voqManager->GetNSramBufferOccupy(voqId);
    uint64_t nDramBufferOccupy = voqManager->GetNDramBufferOccupy(voqId);
    uint64_t nTotalDroppedBytes = voqManager->GetNTotalDroppedBytes(voqId);
    uint64_t nTotalDroppedPackets = voqManager->GetNTotalDroppedPackets(voqId);
    uint64_t nSramUniqueDequeuedPackets = voqManager->GetNSramUniqueDequeuedPackets(voqId);
    uint64_t nDramUniqueDequeuedPackets = voqManager->GetNDramUniqueDequeuedPackets(voqId);
    uint64_t nUniqueDequeuedPackets =
        nSramUniqueDequeuedPackets + nDramUniqueDequeuedPackets;
    double sramUniqueDequeueProb =
        nUniqueDequeuedPackets > 0
            ? static_cast<double>(nSramUniqueDequeuedPackets) / nUniqueDequeuedPackets
            : 0.0;
    int state = static_cast<int>(voqManager->GetState(voqId));

    *(streams[id])->GetStream() 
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
        << state << ","
        << nSramUniqueDequeuedPackets << ","
        << nDramUniqueDequeuedPackets << ","
        << sramUniqueDequeueProb
        << std::endl;
}

inline void
TraceVOQUsage(std::vector<Ptr<OutputStreamWrapper>> streams, uint32_t voqId, Ptr<const Node> node)
{
    uint32_t port = voqId / TrafficManager::MAX_TC_NUM;
    uint32_t prio = voqId % TrafficManager::MAX_TC_NUM;
    TraceVOQUsage(streams, port, prio, node);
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

// inline void
// TracePortTxComplete(std::vector<uint64_t>* pTotalBytes, uint32_t port, uint64_t psize)
// {
//     (*pTotalBytes)[port] += psize;
// }

inline void
TracePortTxComplete(std::vector<std::vector<uint64_t>>* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    uint32_t id = node->GetId();
    uint32_t port = packet->GetTmDstPort();
    uint64_t psize = packet->GetSize();

    (*pTotalBytes)[id][port] += psize;
}

inline void
TracePortTxComplete(uint64_t* pTotalBytes, Ptr<const Packet> packet)
{
    *pTotalBytes += packet->GetSize();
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
TracePacketReadDelay(std::vector<Ptr<OutputStreamWrapper>> streams, Ptr<const QueueDiscItem> item, Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t id = node->GetId();
    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t prio = item->GetPacket()->GetTmTrafficClass();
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

    *(streams[id])->GetStream() 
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
TracePacketArrival(std::vector<Ptr<OutputStreamWrapper>> streams,
                   Ptr<const QueueDiscItem> item,
                   AdmissionControl::AdmissionCheckResult result,
                   Ptr<const Node> node)
{
    Time now = Simulator::Now();

    uint32_t id = node->GetId();
    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t prio = item->GetPacket()->GetTmTrafficClass();
    uint32_t bm_result = static_cast<uint32_t>(result);
    
    *(streams[id])->GetStream() 
        << now.GetSeconds() << "," 
        << port << "," 
        << prio << ","
        << bm_result
        << std::endl;
    
}

// inline void
// TraceOffChipBufferRwComplete(std::vector<uint64_t>* pTotalBytes,
//                              std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                              RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
//     Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t opsize = contiguous->GetDramOpsize();

//     (*pTotalBytes)[id] += opsize;
//     (*qTotalBytes)[id][port][priority][qIndex] += opsize;
// }

// inline void
// TraceWCacheRwComplete(std::vector<uint64_t>* pTotalBytes,
//                       std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                       RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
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
//         (*pTotalBytes)[id] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//         (*qTotalBytes)[id][port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//     }
//     else if (type == PacketRead)
//     {
//         (*pTotalBytes)[id] += opsize;
//         (*qTotalBytes)[id][port][priority][qIndex] += opsize;
//     }
// }

// inline void
// TraceSramRwComplete(std::vector<uint64_t>* pTotalBytes,
//                     std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                     RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     // For Sram it read and write in a unit of Packet.
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t psize = packet->GetSize();

//     if (type == PacketRead) {
//         (*pTotalBytes)[id] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
//         (*qTotalBytes)[id][port][priority][qIndex] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
//     }
//     else if (type == PacketWrite) {
//         (*pTotalBytes)[id] += psize;
//         (*qTotalBytes)[id][port][priority][qIndex] += psize;
//     }
// }

// inline void
// TraceBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
//                  RwType type,
//                  Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     Time now = Simulator::Now();
//     uint32_t id = node->GetId();
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
//     uint64_t onChipUsed = mmu->GetOnChipBufferSize() - mmu->GetOnChipBufferRemain();
//     uint64_t wcacheUsed = 0;
//     uint64_t dramUsed = 0;
//     if (offChipBuffer)
//     {
//         wcacheUsed = offChipBuffer->GetWcacheUsed();
//         dramUsed = offChipBuffer->GetDramSize() - offChipBuffer->GetDramRemain();
//     }
//     *(stream[id])->GetStream() << now.GetSeconds() << "," << onChipUsed << "," << wcacheUsed << ","
//                          << dramUsed << std::endl;
// }

// inline void
// TraceQueueUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
//                 Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     Time now = Simulator::Now();
//     uint32_t id = node->GetId();
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint64_t queueSize = mmu->GetQueueUsedBuffer(port, priority, qIndex);
//     *(stream[id])->GetStream() << now.GetSeconds() << "," << port << "," << priority << ","
//                          << qIndex << "," << queueSize << std::endl;
// }

// inline void
// TraceWCacheBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream, 
//                        std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes, RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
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
//         (*qTotalBytes)[id][port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
//     }
//     else if (type == PacketReadWCache)
//     {
//         (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
//     }

//     *(stream[id])->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[id][port][priority][qIndex]
//                          << std::endl;
// }

// inline void
// TraceSramBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
//                      std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                      RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);  
//     Time now = Simulator::Now();
//     uint32_t id = node->GetId();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t psize = packet->GetSize();

//     if (type == PacketWrite)
//     {
//         (*qTotalBytes)[id][port][priority][qIndex] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[id][port][priority][qIndex] -= psize;
//     }

//     *(stream[id])->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[id][port][priority][qIndex]
//                          << std::endl;
// }

// inline void
// TraceHbmBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
//                     std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                     RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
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
//         (*qTotalBytes)[id][port][priority][qIndex] += opsize;
//     }
//     else if (type == PacketRead)
//     {
//         (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
//     }

//     //double utilize = (*qTotalBytes)[port][priority][qIndex] / (double) dramUsed;

//     *(stream[id])->GetStream() << now.GetSeconds() << ","
//                          << port << ","
//                          << priority << ","
//                          << qIndex << ","
//                          << (*qTotalBytes)[id][port][priority][qIndex] << ","
//                          << dramUsed << ","
//                          << std::endl;
// }

// // Note that an event function has 6 arguments at most
// inline void
// TraceThroughput(Ptr<OutputStreamWrapper> stream,
//                    uint64_t* pReadBytes,
//                    uint64_t* pWriteBytes,
//                    uint64_t prevReadBytes,
//                    uint64_t prevWriteBytes,
//                    Time measureWindow)
// {
//     if (*pReadBytes > prevReadBytes || *pWriteBytes > prevWriteBytes)
//     {
//         Time now = Simulator::Now();
//         uint64_t readRate = (*pReadBytes - prevReadBytes) * 8L / measureWindow.GetSeconds();
//         uint64_t writeRate = (*pWriteBytes - prevWriteBytes) * 8L / measureWindow.GetSeconds();
//         *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
//                              << readRate << "," << writeRate << std::endl;
//     }
//     Simulator::Schedule(measureWindow,
//                         &TraceThroughput,
//                         stream,
//                         pReadBytes,
//                         pWriteBytes,
//                         *pReadBytes,
//                         *pWriteBytes,
//                         measureWindow);
// }

// // Note that an event function has 6 arguments at most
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
// TraceMmuDecision(std::vector<Ptr<OutputStreamWrapper>> stream,
//                  Ptr<const Packet> packet,
//                  uint32_t result,
//                  Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
//     Time now = Simulator::Now();
//     uint32_t id = node->GetId();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     uint32_t sqId = packet->GetMmuUsedSqId();
//     uint64_t qTotalRcvd = mmu->GetQueueTotalReceived(port, priority, qIndex);
//     uint64_t qMaxUsed = mmu->GetQueueMaxUsedBuffer(port, priority, qIndex);
//     uint64_t qSize = mmu->GetQueueUsedBuffer(port, priority, qIndex);
//     *(stream[id])->GetStream() << now.GetSeconds() << "," << port << "," << sqId << "," << priority << "," << qIndex
//                          << "," << result << "," << qTotalRcvd << "," << qMaxUsed << "," << qSize << std::endl;
// }

// inline void
// TracePortTxComplete(std::vector<std::vector<uint64_t>>* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr); 
//     uint32_t id = node->GetId();
//     uint32_t psize = packet->GetSize();
//     uint32_t port = packet->GetMmuUsedPort();
//     (*pTotalBytes)[id][port] += psize;
// }

// inline void
// TraceQueueTxComplete(std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
//                      Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr); 
//     uint32_t id = node->GetId();
//     uint32_t psize = packet->GetSize();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t priority = packet->GetMmuUsedPriority();
//     uint32_t qIndex = packet->GetMmuUsedQueueId();
//     (*qTotalBytes)[id][port][priority][qIndex] += psize;
// }

// inline void
// TraceSqTxComplete(std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
//                   Ptr<const Packet> packet, Ptr<const Node> node)
// {
//     NS_ASSERT(node != nullptr && packet != nullptr);
//     uint32_t id = node->GetId();
//     uint32_t psize = packet->GetSize();
//     uint32_t port = packet->GetMmuUsedPort();
//     uint32_t sq = packet->GetMmuUsedSqId();
//     (*qTotalBytes)[id][port][sq] += psize;
// }

// inline void
// TracePortThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* pTotalBytes, Time measureWindow)
// {
//     if (*pTotalBytes > 0)
//     {
//         Time now = Simulator::Now();
//         uint64_t sendRate = *pTotalBytes * 8L / measureWindow.GetSeconds();
//         *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
//                              << sendRate << std::endl;
//     }
//     Simulator::Schedule(measureWindow, &TracePortThroughput, stream, pTotalBytes, measureWindow);
//     *pTotalBytes = 0;
// }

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
//     *qTotalBytes = 0;
// }


} // namespace ns3

#endif
