#ifndef DRAM_BUNDLE_H
#define DRAM_BUNDLE_H

#include "ns3/queue-item.h"
#include "ns3/net-device.h"
#include "ns3/nstime.h"
#include "ns3/node.h"
#include "ns3/ptr.h"
#include "ns3/traced-callback.h"
#include "ns3/traced-value.h"

#include <cstdint>
#include <sys/stat.h>
#include <sys/types.h>
#include <unordered_map>
#include <vector>

namespace ns3 {

class DramBundle : public SimpleRefCount<DramBundle>
{
  public:    
    DramBundle();
    ~DramBundle();

    const std::vector<Ptr<QueueDiscItem>>& GetItems() const;
    Ptr<QueueDiscItem> GetItem(size_t index) const;
    
    void AddOneItem(Ptr<QueueDiscItem> item, uint32_t chunckSize, uint32_t chunckNum);
    void Free(uint32_t size);

    void SetDramBundleId(uint32_t id);
    uint32_t GetDramBundleId() const;

    void SetCurrentSize(uint32_t size);
    uint32_t GetCurrentSize() const;
    
    void SetWcacheChunckOccupy(uint32_t occupy);
    uint32_t GetWcacheChunckOccupy() const;

    void SetNextOffset(uint32_t offset);
    uint32_t GetNextOffset() const;

    void SetBaseAddr(uint64_t addr);
    uint64_t GetBaseAddr() const;

    void SetChannelIdMap(uint32_t offset, uint32_t id);
    uint32_t GetChannelIdMap(uint32_t offset) const;

    void MarkChannelUsed(uint32_t id);
    bool IsChannelUsed(uint32_t id);

    void CleanUp();

    void SetRank(uint64_t rank);
    uint64_t GetRank() const;

    void SetNextMapOffset(uint32_t offset);
    uint32_t GetNextMapOffset() const;
  private:
    std::vector<Ptr<QueueDiscItem>> m_items;
    
    uint32_t m_dramBundleId;
    uint64_t m_baseAddr;

    uint32_t m_currentSize;
    uint32_t m_wcacheChunckOccupy;
    uint32_t m_nextOffset;

    std::unordered_map<uint32_t, uint32_t> m_channelIdMap;
    std::unordered_map<uint32_t, bool> m_channelUsedMap;
    uint32_t m_nextMapOffset;

    uint64_t m_rank; // smallest rank in this bundle
};

}

#endif /* DRAM_BUNDLE_H */