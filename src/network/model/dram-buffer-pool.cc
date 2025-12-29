#include <vector>

#include "dram-buffer-pool.h"
#include "packet.h"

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
        TypeId("ns3::ContiguousBufferPool")
            .SetParent<BufferPool>()
            .SetGroupName("Network")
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
DramBufferPool::Setup() 
{
    NS_LOG_FUNCTION(this);

    //initial free buffer pool
    for (size_t i = 0; i < m_nTotalBufferNum; i++) 
    {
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
DramBufferPool::DoAlloc(std::vector<Ptr<Packet>> &packetStored, bool allocCache)
{
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT(!m_freeBufferPool.empty());
    
    // alloc next buffer slot
    BufferDescripter bd = m_freeBufferPool.front();
    m_freeBufferPool.pop_front();

    // update metadata
    bd.m_bufferStoredSize = GetBufferSize();
    if (allocCache) {
        bd.m_bufferCachedSize = GetBufferSize();
    }
    bd.m_packetStored = packetStored;

    // mark buffer as allcoated
    m_allocatedBufferPool[bd.m_bufferId] = bd;

    // record packet buffer id
    for (auto &packet : packetStored) {
      packet->SetDramBufferId(bd.m_bufferId);
    }

    return bd.m_bufferId;
}

bool 
DramBufferPool::DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<Packet>> &packetStored, bool isCached, uint64_t &bufferFreed)
{
    NS_LOG_FUNCTION(this);

    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT(it != m_allocatedBufferPool.end());

    BufferDescripter &bd = it->second;
    NS_ASSERT(bd.m_bufferId == bufferId);

    bufferFreed = 0;
    if (isCached) {
        bd.m_bufferCachedSize -= size;
        if (bd.m_bufferCachedSize == 0) {
            packetStored = bd.m_packetStored;
            return true;
        }
    } else {
        bd.m_bufferStoredSize -= size;
        if (bd.m_bufferStoredSize == 0) {
            bufferFreed = 1;
            packetStored = std::move(bd.m_packetStored);
            
            bd.m_packetStored.clear();
            bd.m_bufferStoredSize = 0;
            bd.m_bufferCachedSize = 0;
            
            m_freeBufferPool.emplace_back(std::move(bd));
            m_allocatedBufferPool.erase(it);

            return true;
        }
    }

    return false;
}

} // namespace ns3
