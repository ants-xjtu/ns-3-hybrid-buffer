#include <vector>

#include "dram-buffer-pool.h"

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
        BufferDescripter bd;
        bd.m_bufferId = i;
        bd.m_bufferStoredSize = 0;
        bd.m_bufferCachedSize = 0;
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
    BufferDescripter bd = m_freeBufferPool.front();
    m_freeBufferPool.pop_front();

    // update metadata
    bd.m_bufferStoredSize = 0; // dram write can not be done immediately
    if (allocCache) {
        bd.m_bufferCachedSize = GetBufferSize();
    }
    bd.m_items = items;

    // mark buffer as allcoated
    m_allocatedBufferPool[bd.m_bufferId] = bd;

    // record packet buffer id
    for (auto &item : items) {
        item->GetPacket()->SetDramBufferId(bd.m_bufferId);
    }

    return bd.m_bufferId;
}

bool 
DramBufferPool::DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached, uint64_t &bufferFreed)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "free buffer " << (isCached ? "cache" : "") << ", id: " << bufferId << std::endl; 

    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT_MSG(it != m_allocatedBufferPool.end(), "DramBufferPool::DoFree: buffer not found");

    BufferDescripter &bd = it->second;
    NS_ASSERT_MSG(bd.m_bufferId == bufferId, "DramBufferPool::DoFree: buffer id mismatch");

    bufferFreed = 0;
    if (isCached) {
        // std::cout << bd.m_bufferId << ", " << bd.m_bufferCachedSize << ", " << size << std::endl;
        // NS_ASSERT(false);
        NS_ASSERT_MSG(bd.m_bufferCachedSize > 0, "DramBufferPool::DoFree: buffer cache already freed");
        bd.m_bufferCachedSize -= size;
        if (bd.m_bufferCachedSize == 0) {
            items = bd.m_items;
            return true;
        }
    } else {
        NS_ASSERT_MSG(bd.m_bufferStoredSize > 0, "DramBufferPool::DoFree: buffer already freed");
        bd.m_bufferStoredSize -= size;
        if (bd.m_bufferStoredSize == 0) {
            bufferFreed = 1;
            items = std::move(bd.m_items);
            
            bd.m_items.clear();
            bd.m_bufferStoredSize = 0;
            bd.m_bufferCachedSize = 0;
            
            m_freeBufferPool.emplace_back(std::move(bd));
            m_allocatedBufferPool.erase(it);

            return true;
        }
    }

    return false;
}

void
DramBufferPool::DoAddStoredSize(uint64_t bufferId, uint64_t size)
{
    NS_LOG_FUNCTION(this);
    
    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT(it != m_allocatedBufferPool.end());

    BufferDescripter &bd = it->second;
    NS_ASSERT(bd.m_bufferId == bufferId);

    bd.m_bufferStoredSize += size;
}

uint64_t
DramBufferPool::DoGetStoredSize(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT(it != m_allocatedBufferPool.end());

    BufferDescripter &bd = it->second;
    NS_ASSERT(bd.m_bufferId == bufferId);
    
    return bd.m_bufferStoredSize;
}

} // namespace ns3
