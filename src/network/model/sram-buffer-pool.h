#ifndef SRAM_BUFFER_POOL_H
#define SRAM_BUFFER_POOL_H

#include "buffer-pool.h"
#include "off-chip-buffer.h"
#include "packet.h"

#include "ns3/memory-system.h"
#include "ns3/ptr.h"
#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/traced-callback.h"
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ns3 
{
class BufferPool;

class SramBufferPool : public BufferPool 
{
  
  public:
    /**
     * \brief Get the TypeId.
     *
     * \return The TypeId for this class.
     */
    static TypeId GetTypeId();

    SramBufferPool();
    ~SramBufferPool() override;
  protected:
    void DoInitialize() override;
  private:
    int DoAlloc(std::vector<Ptr<Packet>> &packetStored, bool allocCache) override;
    bool DoFree(uint64_t bufferId, uint64_t size, std::vector<Ptr<Packet>> &packetStored, bool isCached, uint64_t &bufferFreed) override;
    void DoAddStoredSize(uint64_t bufferId, uint64_t size) override;
    uint64_t DoGetStoredSize(uint64_t bufferId) override;

    using FreeBufferPool = std::deque<BufferDescripter>;
    using AllocatedBufferPool = std::unordered_map<int, std::vector<BufferDescripter>>;

    FreeBufferPool m_freeBufferPool; //<! Free buffer pool
    AllocatedBufferPool m_allocatedBufferPool; //<! Assigned buffers
};
} // namespace ns3

#endif /* SRAM_BUFFER_POOL_H */