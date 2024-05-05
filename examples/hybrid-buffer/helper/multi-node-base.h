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

    void SetupConfig(const std::string& config_path) override;
    void SetupSimulator() override;

    void EnableHbmThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableHbmThroughputTracing = true;
        m_hbmThroughputMeasureWindow = measureWindow;
    }

    void EnableWCacheThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableWCacheThroughputTracing = true;
        m_wcacheThroughputMeasureWindow = measureWindow;
    }

    void EnableSramThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableSramThroughputTracing = true;
        m_sramThroughputMeasureWindow = measureWindow;
    }

    void EnableQueueWCacheTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableQueueWCacheTracing = true;
        m_queueWCacheMeasureWindow = measureWindow;
    }

    void EnableQueueSramTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableQueueSramTracing = true;
        m_queueSramMeasureWindow = measureWindow;
    }

    void EnableQueueHbmTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableQueueHbmTracing = true;
        m_queueHbmMeasureWindow = measureWindow;
    }

    void EnableBufferUsageTracing()
    {
        m_enableBufferUsageTracing = true;
    }

    void EnableQueueUsageTracing()
    {
        m_enableQueueUsageTracing = true;
    }

    void EnableBmResultTracing()
    {
        m_enableBmResultTracing = true;
    }

    void EnablePortThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enablePortThroughputTracing = true;
        m_portThroughputMeasureWindow = measureWindow;
    }

    void EnableQueueThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableQueueThroughputTracing = true;
        m_queueThroughputMeasureWindow = measureWindow;
    }

    void EnableSqThroughputTracing(Time measureWindow = MilliSeconds(1))
    {
        m_enableSqThroughputTracing = true;
        m_sqThroughputMeasureWindow = measureWindow;
    }

  protected:
    ObjectFactory m_simulatorFactory;
    Ptr<MultiNodeSimulatorImpl> m_multi_node_sim;    

    // Tracing
    // Throughput
    bool m_enableHbmThroughputTracing;
    bool m_enableWCacheThroughputTracing;
    bool m_enableSramThroughputTracing;
    std::vector<uint64_t> m_hbmReadBytes;
    std::vector<uint64_t> m_hbmWriteBytes;
    std::vector<uint64_t> m_wcacheReadBytes;
    std::vector<uint64_t> m_wcacheWriteBytes;
    std::vector<uint64_t> m_sramReadBytes;
    std::vector<uint64_t> m_sramWriteBytes;
    Time m_hbmThroughputMeasureWindow;
    Time m_wcacheThroughputMeasureWindow;
    Time m_sramThroughputMeasureWindow;
    bool m_enableBufferUsageTracing;
    bool m_enableQueueUsageTracing;
    bool m_enableBmResultTracing;
    bool m_enablePortThroughputTracing;
    bool m_enableQueueThroughputTracing;
    bool m_enableSqThroughputTracing;
    // Queue level Buffer Usage and Throughput
    bool m_enableQueueWCacheTracing;
    bool m_enableQueueSramTracing;
    bool m_enableQueueHbmTracing;
    Time m_portThroughputMeasureWindow;
    Time m_queueThroughputMeasureWindow;
    Time m_sqThroughputMeasureWindow;
    Time m_queueWCacheMeasureWindow;
    Time m_queueSramMeasureWindow;
    Time m_queueHbmMeasureWindow;
    std::vector<std::vector<uint64_t>> m_portSendBytes;
    std::vector<std::vector<std::vector<uint64_t>>> m_sqSendBytes;
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_queueSendBytes;

    /// @brief WCache Throughput Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qWCacheWriteBytes;
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qWCacheReadBytes;
    /// @brief WCache Usage Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qWCacheLength;

    /// @brief Sram Throughput Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qSramWriteBytes;
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qSramReadBytes;
    /// @brief Sram Usage Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qSramLength;

    /// @brief Sram Throughput Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qHbmWriteBytes;
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qHbmReadBytes;
    /// @brief Sram Usage Per Queue.
    std::vector<std::vector<std::vector<std::vector<uint64_t>>>> m_qHbmLength;
};

} // namespace hb

typedef enum
{
    PacketRead = 0,
    PacketReadWCache = 1,
    PacketWrite = 2
} RwType;

inline void
TraceOffChipBufferRwComplete(std::vector<uint64_t>* pTotalBytes,
                             std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                             RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
    Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t opsize = contiguous->GetDramOpsize();

    (*pTotalBytes)[id] += opsize;
    (*qTotalBytes)[id][port][priority][qIndex] += opsize;
}

inline void
TraceWCacheRwComplete(std::vector<uint64_t>* pTotalBytes,
                      std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                      RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
    Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
    uint32_t opsize = contiguous->GetDramOpsize();

    if (type == PacketWrite)
    {
        (*pTotalBytes)[id] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
        (*qTotalBytes)[id][port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
    }
    else if (type == PacketRead)
    {
        (*pTotalBytes)[id] += opsize;
        (*qTotalBytes)[id][port][priority][qIndex] += opsize;
    }
}

inline void
TraceSramRwComplete(std::vector<uint64_t>* pTotalBytes,
                    std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                    RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    // For Sram it read and write in a unit of Packet.
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t psize = packet->GetSize();

    if (type == PacketRead) {
        (*pTotalBytes)[id] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
        (*qTotalBytes)[id][port][priority][qIndex] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
    }
    else if (type == PacketWrite) {
        (*pTotalBytes)[id] += psize;
        (*qTotalBytes)[id][port][priority][qIndex] += psize;
    }
}

inline void
TraceBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
                 RwType type,
                 Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    Time now = Simulator::Now();
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
    uint64_t onChipUsed = mmu->GetOnChipBufferSize() - mmu->GetOnChipBufferRemain();
    uint64_t wcacheUsed = 0;
    uint64_t dramUsed = 0;
    if (offChipBuffer)
    {
        wcacheUsed = offChipBuffer->GetWcacheUsed();
        dramUsed = offChipBuffer->GetDramSize() - offChipBuffer->GetDramRemain();
    }
    *(stream[id])->GetStream() << now.GetSeconds() << "," << onChipUsed << "," << wcacheUsed << ","
                         << dramUsed << std::endl;
}

inline void
TraceQueueUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
                Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    Time now = Simulator::Now();
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint64_t queueSize = mmu->GetQueueUsedBuffer(port, priority, qIndex);
    *(stream[id])->GetStream() << now.GetSeconds() << "," << port << "," << priority << ","
                         << qIndex << "," << queueSize << std::endl;
}

inline void
TraceWCacheBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream, 
                       std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes, RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
    Time now = bufferPool->GetCurrentTime();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t opsize = bufferPool->GetDramOpsize();
    uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

    if (type == PacketWrite)
    {
        (*qTotalBytes)[id][port][priority][qIndex] += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);
    }
    else if (type == PacketRead)
    {
        (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
    }
    else if (type == PacketReadWCache)
    {
        (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
    }

    *(stream[id])->GetStream() << now.GetSeconds() << ","
                         << port << ","
                         << priority << ","
                         << qIndex << ","
                         << (*qTotalBytes)[id][port][priority][qIndex]
                         << std::endl;
}

inline void
TraceSramBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
                     std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                     RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);  
    Time now = Simulator::Now();
    uint32_t id = node->GetId();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t psize = packet->GetSize();

    if (type == PacketWrite)
    {
        (*qTotalBytes)[id][port][priority][qIndex] += psize + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
    }
    else if (type == PacketRead)
    {
        (*qTotalBytes)[id][port][priority][qIndex] -= psize;
    }

    *(stream[id])->GetStream() << now.GetSeconds() << ","
                         << port << ","
                         << priority << ","
                         << qIndex << ","
                         << (*qTotalBytes)[id][port][priority][qIndex]
                         << std::endl;
}

inline void
TraceHbmBufferUsage(std::vector<Ptr<OutputStreamWrapper>> stream,
                    std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                    RwType type, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
    Time now = bufferPool->GetCurrentTime();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t opsize = bufferPool->GetDramOpsize();
    uint64_t dramUsed = bufferPool->GetDramSize() - bufferPool->GetDramRemain();

    if (type == PacketWrite)
    {
        (*qTotalBytes)[id][port][priority][qIndex] += opsize;
    }
    else if (type == PacketRead)
    {
        (*qTotalBytes)[id][port][priority][qIndex] -= opsize;
    }

    //double utilize = (*qTotalBytes)[port][priority][qIndex] / (double) dramUsed;

    *(stream[id])->GetStream() << now.GetSeconds() << ","
                         << port << ","
                         << priority << ","
                         << qIndex << ","
                         << (*qTotalBytes)[id][port][priority][qIndex] << ","
                         << dramUsed << ","
                         << std::endl;
}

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

inline void
TraceMmuDecision(std::vector<Ptr<OutputStreamWrapper>> stream,
                 Ptr<const Packet> packet,
                 uint32_t result,
                 Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    Ptr<SwitchMmu> mmu = node->GetObject<SwitchMmu>();
    Time now = Simulator::Now();
    uint32_t id = node->GetId();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t sqId = packet->GetMmuUsedSqId();
    uint64_t qTotalRcvd = mmu->GetQueueTotalReceived(port, priority, qIndex);
    uint64_t qMaxUsed = mmu->GetQueueMaxUsedBuffer(port, priority, qIndex);
    uint64_t qSize = mmu->GetQueueUsedBuffer(port, priority, qIndex);
    *(stream[id])->GetStream() << now.GetSeconds() << "," << port << "," << sqId << "," << priority << "," << qIndex
                         << "," << result << "," << qTotalRcvd << "," << qMaxUsed << "," << qSize << std::endl;
}

inline void
TracePortTxComplete(std::vector<std::vector<uint64_t>>* pTotalBytes, Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr); 
    uint32_t id = node->GetId();
    uint32_t psize = packet->GetSize();
    uint32_t port = packet->GetMmuUsedPort();
    (*pTotalBytes)[id][port] += psize;
}

inline void
TraceQueueTxComplete(std::vector<std::vector<std::vector<std::vector<uint64_t>>>>* qTotalBytes,
                     Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr); 
    uint32_t id = node->GetId();
    uint32_t psize = packet->GetSize();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t priority = packet->GetMmuUsedPriority();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    (*qTotalBytes)[id][port][priority][qIndex] += psize;
}

inline void
TraceSqTxComplete(std::vector<std::vector<std::vector<uint64_t>>>* qTotalBytes,
                  Ptr<const Packet> packet, Ptr<const Node> node)
{
    NS_ASSERT(node != nullptr && packet != nullptr);
    uint32_t id = node->GetId();
    uint32_t psize = packet->GetSize();
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t sq = packet->GetMmuUsedSqId();
    (*qTotalBytes)[id][port][sq] += psize;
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
TraceSqThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* pTotalBytes, Time measureWindow)
{
    if (*pTotalBytes > 0)
    {
        Time now = Simulator::Now();
        uint64_t sendRate = *pTotalBytes * 8L / measureWindow.GetSeconds();
        *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
                             << sendRate << std::endl;
    }
    Simulator::Schedule(measureWindow, &TraceSqThroughput, stream, pTotalBytes, measureWindow);
    *pTotalBytes = 0;
}

inline void
TraceQueueThroughput(Ptr<OutputStreamWrapper> stream, uint64_t* qTotalBytes, Time measureWindow)
{
    if (*qTotalBytes > 0)
    {
        Time now = Simulator::Now();
        uint64_t sendRate = *qTotalBytes * 8L / measureWindow.GetSeconds();
        *stream->GetStream() << (now - measureWindow).GetSeconds() << "," << now.GetSeconds() << ","
                             << sendRate << std::endl;
    }
    Simulator::Schedule(measureWindow, &TraceQueueThroughput, stream, qTotalBytes, measureWindow);
    *qTotalBytes = 0;
}


} // namespace ns3

#endif
