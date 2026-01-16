#ifndef BUFFERPOOL_H
#define BUFFERPOOL_H

#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/object.h"
#include "ns3/ptr.h"
#include "ns3/nstime.h"
#include "ns3/memory-system.h"
#include "ns3/traced-callback.h"
#include "ns3/queue-item.h"

#include <cstdint>
#include <vector>

namespace ns3 
{

class BufferPool : public Object 
{
  public:
    struct BufferDescriptor
    {
        int m_bufferId;
        uint64_t m_bufferAllocatedSize; // buffer allocated size
        uint64_t m_bufferFreedSize; // how much buffer has been freed
        uint64_t m_bufferStoredSize; // buffer used in ram, e.g. sram / dram
        uint64_t m_bufferCachedSize; // buffer used in cache
        std::vector<Ptr<QueueDiscItem>> m_items;
    };
  public:
    struct Stats {
      uint64_t nAllocatedBufferNum;

      Stats();

      uint64_t GetNAllocatedBuffer() const;
    };

    static TypeId GetTypeId();
    
    void SetBufferSize(uint64_t bufferSize);

    void SetBufferNum(uint64_t bufferNum);

    uint64_t GetBufferSize() const;

    uint64_t GetNTotalBuffer() const;

    uint64_t GetNFreeBuffer() const;

    uint64_t GetNAllocatedBuffer() const;

    bool Alloc(std::vector<Ptr<QueueDiscItem>> &items, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache = false);

    bool Alloc(Ptr<QueueDiscItem> &item, uint64_t bufferOccupy, uint64_t &bufferId, bool allocCache = false);

    bool Free(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached = false);

    void AddBufferStoredSize(uint64_t bufferId, uint64_t size);

    BufferDescriptor& GetAllocatedBuffer(uint64_t bufferId); 
    
    uint64_t GetBufferStoredSize(uint64_t bufferId);
    uint64_t GetBufferFreedSize(uint64_t bufferId);
    uint64_t GetBufferAllocatedSize(uint64_t bufferId);
    uint64_t GetBufferCachedSize(uint64_t bufferId);

    const Stats& GetStats() const;
  protected:
    void DoDispose() override;
    void DoInitialize() override;

    uint64_t m_bufferSize; //!< Size of one buffer(unit: byte)
    uint64_t m_nTotalBufferNum; //!< Number of total buffers

    Stats m_stats;
  private:
    static const inline uint64_t DEFAULT_BUFFER_SIZE = 1 << 10; // 1KB
    static const inline uint64_t DEFAULT_BUFFER_NUM = 1 << 10; // 1K buffers

    virtual int DoAlloc(std::vector<Ptr<QueueDiscItem>> &items, bool allocCache) = 0;
    virtual bool DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached, uint64_t &bufferFreed) = 0;
    virtual BufferDescriptor& DoGetAllocatedBuffer(uint64_t bufferId) = 0;
};
} //namespace ns3

#endif /* BUFFERPOOL_H */
