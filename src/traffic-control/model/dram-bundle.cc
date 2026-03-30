#include "dram-bundle.h"
#include <cstdint>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE("DramBundle");

DramBundle::DramBundle()
    : m_dramBundleId(0),
    m_baseAddr(0),
    m_currentSize(0),
    m_wcacheChunckOccupy(0),
    m_nextOffset(0),
    m_nextMapOffset(0),
    m_rank(0)
{
    NS_LOG_FUNCTION(this);
}

DramBundle::~DramBundle()
{
    NS_LOG_FUNCTION(this);
}

const std::vector<Ptr<QueueDiscItem>>& 
DramBundle::GetItems() const
{
    NS_LOG_FUNCTION(this);
    return m_items;
}
    
Ptr<QueueDiscItem> 
DramBundle::GetItem(size_t index) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(index < m_items.size(), "DramBundle::GetItem: index overflow");
    return m_items[index];
}

void 
DramBundle::AddOneItem(Ptr<QueueDiscItem> item, uint32_t chunckSize, uint32_t chunckNum)
{
    NS_LOG_FUNCTION(this);
    m_items.emplace_back(item);
    m_wcacheChunckOccupy += chunckNum;
    m_currentSize += chunckNum * chunckSize;
    m_nextOffset += chunckNum;
}

void
DramBundle::Free(uint32_t size) {
    NS_LOG_FUNCTION(this);
    m_currentSize -= size;
}

void 
DramBundle::SetDramBundleId(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_dramBundleId = id;
}

uint32_t 
DramBundle::GetDramBundleId() const
{
    NS_LOG_FUNCTION(this);
    return m_dramBundleId;
}

void 
DramBundle::SetCurrentSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_currentSize = size;
}

uint32_t 
DramBundle::GetCurrentSize() const
{
    NS_LOG_FUNCTION(this);
    return m_currentSize;
}

void 
DramBundle::SetWcacheChunckOccupy(uint32_t occupy)
{
    NS_LOG_FUNCTION(this);
    m_wcacheChunckOccupy = occupy;
}
    
uint32_t 
DramBundle::GetWcacheChunckOccupy() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheChunckOccupy;
}

void 
DramBundle::SetNextOffset(uint32_t offset)
{
    NS_LOG_FUNCTION(this);
    m_nextOffset = offset;
}

uint32_t 
DramBundle::GetNextOffset() const
{
    NS_LOG_FUNCTION(this);
    return m_nextOffset;
}

void 
DramBundle::SetBaseAddr(uint64_t addr)
{
    NS_LOG_FUNCTION(this);
    m_baseAddr = addr;
}

uint64_t 
DramBundle::GetBaseAddr() const
{
    NS_LOG_FUNCTION(this);
    return m_baseAddr;
}

void 
DramBundle::SetChannelIdMap(uint32_t offset, uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_channelIdMap[offset] = id;
}
    
uint32_t 
DramBundle::GetChannelIdMap(uint32_t offset) const
{
    NS_LOG_FUNCTION(this);
    uint32_t id = m_channelIdMap.at(offset);
    return id;
}

void 
DramBundle::MarkChannelUsed(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_channelUsedMap[id] = true;
}

bool 
DramBundle::IsChannelUsed(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    return m_channelUsedMap[id];
}

void
DramBundle::CleanUp()
{
    NS_LOG_FUNCTION(this);
    // clear items
    m_items.clear();
    // clear size
    m_currentSize = 0;
    m_wcacheChunckOccupy = 0;
    // clear offset and channel occupy
    m_nextOffset = 0;
    m_channelIdMap.clear();
    m_channelUsedMap.clear();
    m_nextMapOffset = 0;
    // clear rank
    m_rank = 0;
}

void
DramBundle::SetRank(uint64_t rank) 
{
    NS_LOG_FUNCTION(this);
    m_rank = rank;
}

uint64_t
DramBundle::GetRank() const
{
    NS_LOG_FUNCTION(this);
    return m_rank;
}

void
DramBundle::SetNextMapOffset(uint32_t offset)
{
    NS_LOG_FUNCTION(this);
    m_nextMapOffset = offset;
}

uint32_t
DramBundle::GetNextMapOffset() const
{
    NS_LOG_FUNCTION(this);
    return m_nextMapOffset;
}

}