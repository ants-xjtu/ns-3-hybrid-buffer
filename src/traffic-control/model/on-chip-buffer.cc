#include "on-chip-buffer.h"
#include "sram-buffer-pool.h"

#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/object-factory.h"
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
            .SetGroupName("TrafficControl")
            .AddConstructor<OnChipBuffer>()
            .AddAttribute(
                "OffChipBufferPool",
                "Buffer Pool for Off Chip Buffer",
                PointerValue(),
                MakePointerAccessor(&OnChipBuffer::SetOnChipBufferPool, &OnChipBuffer::GetOnChipBufferPool),
                MakePointerChecker<BufferPool>())
            .AddTraceSource("SramWrite",
                            "Write to Sram Buffer",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceBufferWrite),
                            "ns3::OnChipBuffer::TracedCallback")
            .AddTraceSource("SramRead",
                            "Read from Sram Buffer",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceBufferRead),
                            "ns3::OnChipBuffer::TracedCallback")

        ;
    
    return tid;
}

void
OnChipBuffer::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    if (!m_onChipBufferPool) {
        // default 2MB on chip buffer
        m_onChipBufferPool = CreateObjectWithAttributes<SramBufferPool>(
            "BufferSize", UintegerValue(DEFAULT_SRAM_BUFFER_SIZE),
            "TotalBufferNum", UintegerValue(DEFAULT_SRAM_BUFFER_NUM)
        );
    }

    NS_ASSERT_MSG(m_onChipBufferPool, "OnChipBuffer::DoInitialize: on chip buffer pool not set");
    // initialize should be called
    m_onChipBufferPool->Initialize();

    Object::DoInitialize();
}

void
OnChipBuffer::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_onChipBufferPool = nullptr;
    Object::DoDispose();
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

uint64_t
OnChipBuffer::GetNAllocatedOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_onChipBufferPool->GetNAllocatedBuffer();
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

    m_traceBufferWrite(GetObject<Node>());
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

    m_traceBufferRead(GetObject<Node>());
}

void
OnChipBuffer::SetReadCompleteCallback(ReadCompleteCallback func)
{
    NS_LOG_FUNCTION(this);
    m_readComplete = func;
}

} // namespace ns3