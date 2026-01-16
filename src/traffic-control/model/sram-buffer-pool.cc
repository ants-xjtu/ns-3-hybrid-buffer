#include <cstdint>
#include <vector>

#include "sram-buffer-pool.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/simulator.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("SramBufferPool");

NS_OBJECT_ENSURE_REGISTERED(SramBufferPool);

TypeId
SramBufferPool::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::SramBufferPool")
            .SetParent<BufferPool>()
            .SetGroupName("TrafficControl")
            .AddConstructor<SramBufferPool>()
    ;

    return tid;
}

SramBufferPool::SramBufferPool()
{
    NS_LOG_FUNCTION(this);

    m_freeBufferPool.clear();
    m_allocatedBufferPool.clear();
}

SramBufferPool::~SramBufferPool() 
{
    NS_LOG_FUNCTION(this);
}

void
SramBufferPool::DoInitialize() 
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(m_nTotalBufferNum > 0, "SramBufferPool::DoInitialize: buffer num can not be 0");
    NS_ASSERT_MSG(m_bufferSize > 0, "SramBufferPool::DoInitialize: buffer size can not be 0");

    // initial free buffer pool
    for (size_t i = 0; i < m_nTotalBufferNum; i++) {
        BufferDescriptor bd;
        bd.m_bufferId = i;
        bd.m_bufferStoredSize = 0;
        bd.m_bufferCachedSize = 0;
        bd.m_bufferFreedSize = 0;
        bd.m_bufferAllocatedSize = 0;
        m_freeBufferPool.emplace_back(std::move(bd));
    }

    //reserve room for assigned buffer pool
    m_allocatedBufferPool.clear();

    Object::DoInitialize();
}

int
SramBufferPool::DoAlloc(std::vector<Ptr<QueueDiscItem>> &items, bool allocCache)
{
    NS_LOG_FUNCTION(this);
    
    std::vector<BufferDescriptor> allocate_buffer_link;
    for (auto &item: items) {
        uint64_t psize = item->GetPacket()->GetSize();
        item->GetPacket()->ResetSramBufferOccupy();
        while (psize > 0) {
            BufferDescriptor bd = m_freeBufferPool.front();
            m_freeBufferPool.pop_front();

            if (item->GetPacket()->GetSramBufferOccupy() == 0) {
                item->GetPacket()->SetSramBufferId(bd.m_bufferId);
            }
            item->GetPacket()->IncreaseSramBufferOccupy();

            bd.m_bufferAllocatedSize = GetBufferSize();
            bd.m_bufferStoredSize = 0;
            bd.m_bufferCachedSize = 0;
            bd.m_bufferFreedSize = 0;
            bd.m_items.emplace_back(item);

            allocate_buffer_link.emplace_back(std::move(bd));

            psize -= std::min(psize, GetBufferSize());
        }
    }

    NS_ASSERT(!allocate_buffer_link.empty());

    int first_buffer_id = allocate_buffer_link[0].m_bufferId;
    m_allocatedBufferPool[first_buffer_id] = std::move(allocate_buffer_link);

    return first_buffer_id;
}

bool 
SramBufferPool::DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &packetStored, bool isCached, uint64_t &bufferFreed)
{
    NS_LOG_FUNCTION(this);

    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT_MSG(it != m_allocatedBufferPool.end(), "SramBufferPool::DoFree: buffer not found");

    std::vector<BufferDescriptor> &allocate_buffer_link = it->second;

    bufferFreed = allocate_buffer_link.size();

    for (BufferDescriptor &bd : allocate_buffer_link) {
        bd.m_bufferCachedSize = 0;
        bd.m_bufferStoredSize = 0;
        bd.m_bufferFreedSize = 0;
        bd.m_bufferAllocatedSize = 0;

        for (Ptr<QueueDiscItem> item : bd.m_items) {
            item->GetPacket()->ResetSramBufferOccupy();
        }
        bd.m_items.clear();

        m_freeBufferPool.emplace_back(std::move(bd));
    }

    return true;
}

BufferPool::BufferDescriptor&
SramBufferPool::DoGetAllocatedBuffer(uint64_t bufferId)
{
    NS_LOG_FUNCTION(this);
    
    auto it = m_allocatedBufferPool.find(bufferId);
    NS_ASSERT_MSG(it != m_allocatedBufferPool.end(), "SramBufferPool::DoAddStoredSize: buffer not found");

    BufferDescriptor &bd = it->second.at(0);
    NS_ASSERT_MSG(bd.m_bufferId == bufferId, "SramBufferPool::DoAddStoredSize: buffer id mismatch");

    return bd;
}

} // namespace ns3
