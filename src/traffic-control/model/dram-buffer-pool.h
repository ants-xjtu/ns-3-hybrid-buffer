#ifndef DRAM_BUFFER_POOL_H
#define DRAM_BUFFER_POOL_H

#include "buffer-pool.h"
#include "off-chip-buffer.h"

#include "ns3/memory-system.h"
#include "ns3/ptr.h"
#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/traced-callback.h"
#include "ns3/queue-item.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ns3 
{
class BufferPool;

class DramBufferPool : public BufferPool 
{
  
  public:
    /**
     * \brief Get the TypeId.
     *
     * \return The TypeId for this class.
     */
    static TypeId GetTypeId();

    DramBufferPool();
    ~DramBufferPool() override;
  protected:
    void DoInitialize() override;
  private:
    int DoAlloc(std::vector<Ptr<QueueDiscItem>> &items, bool allocCache) override;
    bool DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<QueueDiscItem>> &items, bool isCached, uint64_t &bufferFreed) override;
    void DoAddStoredSize(uint64_t bufferId, uint64_t size) override;
    uint64_t DoGetStoredSize(uint64_t bufferId) override;

    using FreeBufferPool = std::deque<BufferDescripter>;
    using AllocatedBufferPool = std::unordered_map<int, BufferDescripter>;

    FreeBufferPool m_freeBufferPool; //<! Free buffer pool
    AllocatedBufferPool m_allocatedBufferPool; //<! Assigned buffers
};  
} // namespace ns3

#endif /* DRAM_BUFFER_POOL_H */
