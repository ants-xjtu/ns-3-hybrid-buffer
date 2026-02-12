#include "on-chip-buffer.h"
#include "sram-buffer-pool.h"

#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/object-factory.h"
#include "ns3/pointer.h"
#include "ns3/simulator.h"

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
            .AddTraceSource("SramWriteDone",
                            "Sram Buffer Write Complete",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceBufferWriteDone),
                            "ns3::OnChipBuffer::TracedCallback")
            .AddTraceSource("SramReadDone",
                            "Sram Buffer Read Complete",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceBufferReadDone),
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
OnChipBuffer::Write(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    uint64_t buffer_id;
    uint64_t psize = item->GetSize();
    uint64_t buffer_occupy = (psize + GetOnChipBufferSize() - 1) / GetOnChipBufferSize();

    // std::cout << "sram write: " << buffer_occupy << std::endl;
    NS_ASSERT_MSG(
        m_onChipBufferPool->Alloc(item, buffer_occupy, buffer_id),
        "OnChipBuffer: Buffer alloc failed" 
    );

    NS_ASSERT_MSG(buffer_occupy == item->GetPacket()->GetSramBufferOccupy(), "OnChipBuffer::Write: sram buffer occupy mismatch");

    // trace write start
    m_traceBufferWrite(GetObject<Node>());
    // trace write done, sram write finished immediately
    uint64_t buffer_size = GetOnChipBufferSize();
    m_traceBufferWriteDone(buffer_occupy * buffer_size);

    // std::cout << "trace sram write done" << std::endl;
}

void
OnChipBuffer::Read(Ptr<QueueDiscItem> item, bool toPort)
{
    NS_LOG_FUNCTION(this);

    int buffer_id = item->GetPacket()->GetSramBufferId();
    std::vector<Ptr<QueueDiscItem>> items;
    uint64_t buffer_occupy = item->GetPacket()->GetSramBufferOccupy();

    NS_ASSERT_MSG(
        m_onChipBufferPool->Free(buffer_id, GetOnChipBufferSize(), items),
        "OnChipBuffer: Buffer free failed"
    );

    // std::cout << "sram buffer occupy: " << item->GetPacket()->GetSramBufferOccupy() << ", id: " << item->GetPacket()->GetUid() << std::endl;
    NS_ASSERT_MSG(0 == item->GetPacket()->GetSramBufferOccupy(), "OnChipBuffer::Read: sram buffer occupy mismatch");

    // trace read start
    m_traceBufferRead(GetObject<Node>());
    // trace read done, sram write finished immediately
    uint64_t buffer_size = GetOnChipBufferSize();
    m_traceBufferReadDone(buffer_occupy * buffer_size);

    if (!m_readComplete.IsNull() && toPort) {
        Simulator::ScheduleNow(&OnChipBuffer::m_readComplete, this, item);
    } 
}

void
OnChipBuffer::SetReadCompleteCallback(ReadCompleteCallback func)
{
    NS_LOG_FUNCTION(this);
    m_readComplete = func;
}

} // namespace ns3