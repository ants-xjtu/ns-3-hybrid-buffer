#include <vector>

#include "dram-buffer-pool.h"
#include "buffer-pool.h"

#include "ns3/packet.h"
#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/simulator.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("DramBufferPool");

NS_OBJECT_ENSURE_REGISTERED(DramBufferPool);

TypeId
DramBufferPool::GetTypeId() 
{
    static TypeId tid = 
        TypeId("ns3::DramBufferPool")
            .SetParent<BufferPool>()
            .SetGroupName("TrafficControl")
            .AddConstructor<DramBufferPool>()
    ;

    return tid;
}

DramBufferPool::DramBufferPool()
{
    NS_LOG_FUNCTION(this);

    m_freeBufferPool.clear();
    m_allocatedBufferPool.clear();
}

DramBufferPool::~DramBufferPool() 
{
    NS_LOG_FUNCTION(this);
}

void
DramBufferPool::DoInitialize() 
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(m_nTotalBufferNum > 0, "DramBufferPool::DoInitialize: buffer num can not be 0");
    NS_ASSERT_MSG(m_bufferSize > 0, "DramBufferPool::DoInitialize: buffer size can not be 0");

    // initial free buffer pool
    for (size_t i = 0; i < m_nTotalBufferNum; i++) {
        BufferDescriptor bd;
        bd.m_bufferId = i;
        bd.m_bufferStoredSize = 0;
        bd.m_bufferCachedSize = 0;
        bd.m_bufferAllocatedSize = 0;
        bd.m_bufferFreedSize = 0;
        m_freeBufferPool.emplace_back(std::move(bd));
    }

    //reserve room for assigned buffer pool
    m_allocatedBufferPool.clear();
}

int
DramBufferPool::DoAlloc(std::vector<Ptr<QueueDiscItem>> &items, bool allocCache)
{
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT_MSG(!m_freeBufferPool.empty(), "DramBufferPool::DoAlloc: no free buffers");
    
    // alloc next buffer slot
    BufferDescriptor bd = m_freeBufferPool.front();
    m_freeBufferPool.pop_front();

    // update metadata
    bd.m_bufferAllocatedSize = GetBufferSize();
    bd.m_bufferStoredSize = 0; // dram write can not be done immediately
    bd.m_bufferFreedSize = 0;
    if (allocCache) {
        bd.m_bufferCachedSize = GetBufferSize();
    }
    bd.m_items = items;

    // mark buffer as allcoated
    m_allocatedBufferPool[bd.m_bufferId] = bd;

    // record packet buffer id
    for (auto &item : items) {
        // std::cout << "alloc dram buffer: " << bd.m_bufferId << ", " << item->GetPacket()->GetUid() << std::endl;
        item->GetPacket()->SetDramBufferId(bd.m_bufferId);
    }

    return bd.m_bufferId;
}

bool 
DramBufferPool::DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached, uint64_t &bufferFreed)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "try dram free buffer " << (isCached ? "cache" : "") << ", id: " << bufferId << std::endl; 

    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT_MSG(it != m_allocatedBufferPool.end(), "DramBufferPool::DoFree: buffer not found");

    BufferDescriptor &bd = it->second;
    NS_ASSERT_MSG(bd.m_bufferId == bufferId, "DramBufferPool::DoFree: buffer id mismatch");

    bufferFreed = 0;
    if (isCached) {
        NS_ASSERT_MSG(bd.m_bufferCachedSize > 0, "DramBufferPool::DoFree: buffer cache already freed");
        bd.m_bufferCachedSize -= size;
        if (bd.m_bufferCachedSize == 0) {
            items = bd.m_items;
            // std::cout << "free dram buffer cache: " << bd.m_bufferId << std::endl; 
            return true;
        }
    } else {
        // std::cout << "free buffer: " << bd.m_bufferId << ", freedsize: " << bd.m_bufferFreedSize << ", stored size: " << bd.m_bufferStoredSize << std::endl;
        NS_ASSERT_MSG(
            bd.m_bufferFreedSize + size <= bd.m_bufferAllocatedSize,
            "DramBufferPool::DoFree: buffer freed size can not large than allocated size"
        );
        bd.m_bufferFreedSize += size;
        if (bd.m_bufferFreedSize == bd.m_bufferAllocatedSize) {
            bufferFreed = 1;
            items = std::move(bd.m_items);
            
            bd.m_items.clear();
            bd.m_bufferStoredSize = 0;
            bd.m_bufferCachedSize = 0;
            bd.m_bufferAllocatedSize = 0;
            bd.m_bufferFreedSize = 0;
            
            m_freeBufferPool.emplace_back(std::move(bd));
            m_allocatedBufferPool.erase(it);

            // std::cout << "free dram buffer: " << bd.m_bufferId << std::endl;
            return true;
        }
    }

    return false;
}

BufferPool::BufferDescriptor&
DramBufferPool::DoGetAllocatedBuffer(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    
    // std::cout << "find buffer: " << bufferId << std::endl;
    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT_MSG(it != m_allocatedBufferPool.end(), "DramBufferPool::DoGetAllocatedBuffer: buffer not found");

    BufferDescriptor &bd = it->second;
    NS_ASSERT_MSG(bd.m_bufferId == bufferId, "DramBufferPool::DoGetAllocatedBuffer: buffer id mismatch");

    return bd;
}

} // namespace ns3
