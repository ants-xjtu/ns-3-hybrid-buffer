#ifndef ON_CHIP_BUFFER_H
#define ON_CHIP_BUFFER_H

#include "buffer-pool.h"
#include "packet.h"
#include "ns3/object.h"
#include <cstdint>

namespace ns3 
{

class OnChipBuffer : public Object
{
  public:
    static TypeId GetTypeId();

    void SetOnChipBufferPool(Ptr<BufferPool> onChipBufferPool);
    Ptr<BufferPool> GetOnChipBufferPool() const;

    void Write(Ptr<Packet> packet);
    void Read(Ptr<Packet> packet);

    uint64_t GetOnChipBufferSize() const;
    uint64_t GetNFreeOnChipBuffer() const;
    uint64_t GetNAllocatedOnChipBuffer() const;

    using ReadCompleteCallback = std::function<void(Ptr<Packet>)>;

    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    Ptr<BufferPool> m_onChipBufferPool;

    Callback<void, Ptr<Packet>> m_readComplete;

    // trace buffer usage
    TracedCallback<Ptr<Node>> m_traceBufferWrite;
    TracedCallback<Ptr<Node>> m_traceBufferRead;
};

} // namespace ns3

#endif /* ON_CHIP_BUFFER_H */