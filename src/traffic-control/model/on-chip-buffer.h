#ifndef ON_CHIP_BUFFER_H
#define ON_CHIP_BUFFER_H

#include "ns3/traced-callback.h"
#include "ns3/packet.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"
#include "ns3/node.h"

#include <cstdint>

namespace ns3 
{

class OnChipBuffer : public Object
{
  public:
    struct Stats 
    {
        uint32_t nAllocatedSramBuffer;

        Stats();
    };

    static TypeId GetTypeId();

    const Stats& GetStats() const;

    void Write(Ptr<QueueDiscItem> item);
    void Read(Ptr<QueueDiscItem> item, bool toPort = true);

    void SetOnChipBufferSize(uint32_t size);
    uint32_t GetOnChipBufferSize() const;

    uint32_t GetNFreeOnChipBuffer() const;
    uint32_t GetNAllocatedOnChipBuffer() const;

    void SetNTotalOnChipBuffer(uint32_t num);
    uint32_t GetNTotalOnChipBuffer() const;

    using ReadCompleteCallback = Callback<void, Ptr<QueueDiscItem>>;
    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
  
    static const inline uint32_t DEFAULT_SRAM_BUFFER_NUM = 1L << 13; // 8K sram buffers
    static const inline uint32_t DEFAULT_SRAM_BUFFER_SIZE = 1L << 8; // 256B
  private:
    ReadCompleteCallback m_readComplete;

    Stats m_stats;

    uint32_t m_sramBufferSize;
    uint32_t m_sramBufferNum;

    // trace buffer usage
    TracedCallback<Ptr<const Node>> m_traceSramBufferAlloc;
    TracedCallback<Ptr<const Node>> m_traceSramBufferFree;

    // trace buffer throughput
    TracedCallback<uint64_t> m_traceSramBufferWriteDone;
    TracedCallback<uint64_t> m_traceSramBufferReadDone;
};

} // namespace ns3

#endif /* ON_CHIP_BUFFER_H */