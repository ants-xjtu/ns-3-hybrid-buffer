#include "buffer-pool.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("BufferPool");

NS_OBJECT_ENSURE_REGISTERED(BufferPool);

BufferPool::Stats::Stats()
    : nAllocatedBufferNum(0)
{
    NS_LOG_FUNCTION(this);
}

uint64_t
BufferPool::Stats::GetNAllocatedBuffer() const
{
    NS_LOG_FUNCTION(this);
    return nAllocatedBufferNum;
}

TypeId
BufferPool::GetTypeId() 
{
    static TypeId tid =
        TypeId("ns3::BufferPool")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddAttribute(
                "BufferSize",
                "The size of one Buffer slot",
                UintegerValue(DEFAULT_BUFFER_SIZE),
                MakeUintegerAccessor(&BufferPool::SetBufferSize, &BufferPool::GetBufferSize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "TotalBufferNum",
                "The total number of buffer slots",
                UintegerValue(DEFAULT_BUFFER_NUM),
                MakeUintegerAccessor(&BufferPool::SetBufferNum, &BufferPool::GetNTotalBuffer),
                MakeUintegerChecker<uint64_t>())
    ;
    
    return tid;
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
    m_nTotalBufferNum = bufferNum;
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
    return m_nTotalBufferNum - m_stats.GetNAllocatedBuffer();
}

uint64_t
BufferPool::GetNAllocatedBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.GetNAllocatedBuffer();
}

bool
BufferPool::Alloc(std::vector<Ptr<QueueDiscItem>> &items, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache)
{
    NS_LOG_FUNCTION(this << bufferOccupy);

    if (bufferOccupy > GetNFreeBuffer()) {
        NS_LOG_WARN("BufferPool: No enough buffers!");
        return false;
    }

    bufferId = DoAlloc(items, allocCache);
    m_stats.nAllocatedBufferNum += bufferOccupy;

    return true;
}

bool
BufferPool::Alloc(Ptr<QueueDiscItem> &item, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache)
{
    NS_LOG_FUNCTION(this << bufferOccupy);
    std::vector<Ptr<QueueDiscItem>> items;
    items.emplace_back(item);
    return Alloc(items, bufferOccupy, bufferId, allocCache);
}

bool
BufferPool::Free(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached)
{
    NS_LOG_FUNCTION(this);

    uint64_t buffer_freed;
    if (DoFree(bufferId, size, items, isCached, buffer_freed)) {
        NS_ASSERT_MSG(m_stats.nAllocatedBufferNum >= buffer_freed, "BufferPool::Free: buffer already freed");
        m_stats.nAllocatedBufferNum -= buffer_freed;
        return true;
    }

    return false;
}

BufferPool::BufferDescriptor&
BufferPool::GetAllocatedBuffer(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    return DoGetAllocatedBuffer(bufferId);
}

void
BufferPool::AddBufferStoredSize(uint64_t bufferId, uint64_t size)
{
    NS_LOG_FUNCTION(this);
    BufferDescriptor &bd = GetAllocatedBuffer(bufferId);
    NS_ASSERT_MSG(
        bd.m_bufferStoredSize + size <= bd.m_bufferAllocatedSize,
        "BufferPool::AddBufferStoredSize: buffer stored size can not large than allocated size"
    );
    bd.m_bufferStoredSize += size;
}

uint64_t
BufferPool::GetBufferStoredSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    const BufferDescriptor &bd = GetAllocatedBuffer(bufferId);
    return bd.m_bufferStoredSize;
}

uint64_t
BufferPool::GetBufferAllocatedSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    BufferDescriptor &bd = GetAllocatedBuffer(bufferId);
    return bd.m_bufferAllocatedSize; 
}

uint64_t
BufferPool::GetBufferFreedSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    BufferDescriptor &bd = GetAllocatedBuffer(bufferId);
    return bd.m_bufferFreedSize; 
}

uint64_t
BufferPool::GetBufferCachedSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    BufferDescriptor &bd = GetAllocatedBuffer(bufferId);
    return bd.m_bufferCachedSize; 
}

const BufferPool::Stats&
BufferPool::GetStats() const
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

} //namespace ns3
