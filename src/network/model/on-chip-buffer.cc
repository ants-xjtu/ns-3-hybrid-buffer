#include "on-chip-buffer.h"
#include "packet.h"
#include "ns3/pointer.h"
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("OnChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OnChipBuffer);

TypeId
OnChipBuffer::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::OnChipBuffer")
            .SetParent<Object>()
            .SetGroupName("Network")
            .AddConstructor<OnChipBuffer>()
            .AddAttribute(
                "OffChipBufferPool",
                "Buffer Pool for Off Chip Buffer",
                PointerValue(),
                MakePointerAccessor(&OnChipBuffer::SetOnChipBufferPool, &OnChipBuffer::GetOnChipBufferPool),
                MakePointerChecker<BufferPool>())
        ;
    
    return tid;
}

void
OnChipBuffer::SetOnChipBufferPool(Ptr<BufferPool> onChipBufferPool) 
{
    NS_LOG_FUNCTION(this << onChipBufferPool);
    m_onChipBufferPool = onChipBufferPool;
}

Ptr<BufferPool>
OnChipBuffer::GetOnChipBufferPool() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferPool;
}

uint64_t
OnChipBuffer::GetOnChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferPool->GetBufferSize();
}

uint64_t
OnChipBuffer::GetNFreeOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferPool->GetNFreeBuffer();
}

void
OnChipBuffer::Write(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);

    uint64_t buffer_id;
    uint64_t psize = packet->GetSize();
    uint64_t buffer_occupy = (psize + GetOnChipBufferSize() - 1) / GetOnChipBufferSize();

    NS_ASSERT_MSG(
        m_onChipBufferPool->Alloc(packet, buffer_occupy, buffer_id),
        "OnChipBuffer: Buffer alloc failed" 
    );
}

void
OnChipBuffer::Read(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this);

    int buffer_id = packet->GetSramBufferId();
    std::vector<Ptr<Packet>> packet_stored;

    NS_ASSERT_MSG(
        m_onChipBufferPool->Free(buffer_id, GetOnChipBufferSize(), packet_stored),
        "OnChipBuffer: Buffer free failed"
    );
}

} // namespace ns3