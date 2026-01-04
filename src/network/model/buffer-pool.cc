#include "buffer-pool.h"
#include "node.h"
#include "packet.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("BufferPool");

NS_OBJECT_ENSURE_REGISTERED(BufferPool);

TypeId
BufferPool::GetTypeId() 
{
    static TypeId tid =
        TypeId("ns3::BufferPool")
            .SetParent<Object>()
            .SetGroupName("network")
            .AddConstructor<BufferPool>()
            .AddAttribute(
                "BufferSize",
                "The size of one Buffer slot",
                UintegerValue(static_cast<uint64_t>(1 << 10)),
                MakeUintegerAccessor(&BufferPool::SetBufferSize, &BufferPool::GetBufferSize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "TotalBufferNum",
                "The total number of buffer slots",
                UintegerValue(static_cast<uint64_t>(1 << 10)),
                MakeUintegerAccessor(&BufferPool::SetBufferNum, &BufferPool::GetNTotalBuffer),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "FreeBufferNum",
                "The number of free buffer slots",
                UintegerValue(static_cast<uint64_t>(1 << 10)),
                MakeUintegerAccessor(&BufferPool::GetNFreeBuffer),
                MakeUintegerChecker<uint64_t>())
           .AddAttribute(
                "AllocatedBufferNum",
                "The number of allocated buffer slots",
                UintegerValue(static_cast<uint64_t>(0)),
                MakeUintegerAccessor(&BufferPool::GetNAllocatedBuffer),
                MakeUintegerChecker<uint64_t>())
    ;
    
    return tid;
}

BufferPool::BufferPool() 
{
    NS_LOG_FUNCTION(this);
}

BufferPool::~BufferPool() 
{
    NS_LOG_FUNCTION(this);
}

void
BufferPool::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    Object::DoInitialize();
}

void
BufferPool::DoDispose()
{
    NS_LOG_FUNCTION(this);
    Object::DoDispose();
}

void
BufferPool::SetBufferSize(uint64_t bufferSize) 
{
    NS_LOG_FUNCTION(this << bufferSize);
    m_bufferSize = bufferSize;
}

void
BufferPool::SetBufferNum(uint64_t bufferNum) 
{
    NS_LOG_FUNCTION(this << bufferNum);
    m_bufferSize = bufferNum;
}

uint64_t
BufferPool::GetBufferSize() const 
{
    NS_LOG_FUNCTION(this);
    return m_bufferSize;
}

uint64_t
BufferPool::GetNTotalBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_nTotalBufferNum;
}

uint64_t
BufferPool::GetNFreeBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_nFreeBufferNum;
}

uint64_t
BufferPool::GetNAllocatedBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_nTotalBufferNum - m_nFreeBufferNum;
}

bool
BufferPool::Alloc(std::vector<Ptr<Packet>> &packetStored, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache)
{
    NS_LOG_FUNCTION(this << bufferOccupy);

    if (bufferOccupy > GetNFreeBuffer()) {
        NS_LOG_WARN("BufferPool: No enough buffers!");
        return false;
    }

    m_nFreeBufferNum -= bufferOccupy;
    bufferId = DoAlloc(packetStored, allocCache);

    return true;
}

bool
BufferPool::Alloc(Ptr<Packet> &packet, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache)
{
    NS_LOG_FUNCTION(this << bufferOccupy);
    std::vector<Ptr<Packet>> packetStored;
    packetStored.emplace_back(packet);
    return Alloc(packetStored, bufferOccupy, bufferId, allocCache);
}

bool
BufferPool::Free(uint64_t bufferId, uint64_t size, std::vector<Ptr<Packet>> &packetStored, bool isCached)
{
    NS_LOG_FUNCTION(this);

    uint64_t buffer_freed;
    if (DoFree(bufferId, size, packetStored, isCached, buffer_freed)) {
        m_nFreeBufferNum += buffer_freed;
        return true;
    }

    return false;
}

void
BufferPool::AddStoredSize(uint64_t bufferId, uint64_t size)
{
    NS_LOG_FUNCTION(this);
    DoAddStoredSize(bufferId, size);
}

uint64_t
BufferPool::GetStoredSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    return DoGetStoredSize(bufferId);
}

} //namespace ns3
