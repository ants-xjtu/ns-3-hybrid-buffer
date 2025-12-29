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

    using ReadCompleteCallback = std::function<void(Ptr<Packet>)>;

    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
  private:
    Ptr<BufferPool> m_onChipBufferPool;

    Callback<void, Ptr<Packet>> m_readComplete;
};

} // namespace ns3

#endif /* ON_CHIP_BUFFER_H */