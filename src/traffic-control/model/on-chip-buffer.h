#ifndef ON_CHIP_BUFFER_H
#define ON_CHIP_BUFFER_H

#include "buffer-pool.h"

#include "ns3/packet.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"

#include <cstdint>

namespace ns3 
{

class OnChipBuffer : public Object
{
  public:
    static TypeId GetTypeId();

    void SetOnChipBufferPool(Ptr<BufferPool> onChipBufferPool);
    Ptr<BufferPool> GetOnChipBufferPool() const;

    void Write(Ptr<QueueDiscItem> item);
    void Read(Ptr<QueueDiscItem> item, bool toPort = true);

    uint64_t GetOnChipBufferSize() const;
    uint64_t GetNFreeOnChipBuffer() const;
    uint64_t GetNAllocatedOnChipBuffer() const;

    using ReadCompleteCallback = Callback<void, Ptr<QueueDiscItem>>;

    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
  
    static const inline uint64_t DEFAULT_SRAM_BUFFER_NUM = 1L << 12; // 4K sram buffers
    static const inline uint64_t DEFAULT_SRAM_BUFFER_SIZE = 1L << 9; // 512B
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    Ptr<BufferPool> m_onChipBufferPool;

    ReadCompleteCallback m_readComplete;

    // trace buffer usage
    TracedCallback<Ptr<const Node>> m_traceBufferWrite;
    TracedCallback<Ptr<const Node>> m_traceBufferRead;
    TracedCallback<uint64_t, Ptr<const Node>> m_traceBufferWriteDone;
    TracedCallback<uint64_t, Ptr<const Node>> m_traceBufferReadDone;
};

} // namespace ns3

#endif /* ON_CHIP_BUFFER_H */