#include "on-chip-buffer.h"

#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/object-factory.h"
#include "ns3/pointer.h"
#include "ns3/simulator.h"
#include "ns3/uinteger.h"

#include <cstdint>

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
                "SramBufferSize",
                "The size of one dram buffer",
                UintegerValue(OnChipBuffer::DEFAULT_SRAM_BUFFER_SIZE),
                MakeUintegerAccessor(&OnChipBuffer::SetOnChipBufferSize, &OnChipBuffer::GetOnChipBufferSize),
                MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "SramBufferNum",
                "The total number of wcache slots",
                UintegerValue(OnChipBuffer::DEFAULT_SRAM_BUFFER_NUM),
                MakeUintegerAccessor(&OnChipBuffer::SetNTotalOnChipBuffer, &OnChipBuffer::GetNTotalOnChipBuffer),
                MakeUintegerChecker<uint32_t>())
            .AddTraceSource("SramBufferAlloc",
                            "Alloc Sram Buffer",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceSramBufferAlloc),
                            "ns3::OnChipBuffer::TracedCallback")
            .AddTraceSource("SramBufferFree",
                            "Free Sram Buffer",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceSramBufferFree),
                            "ns3::OnChipBuffer::TracedCallback")
            .AddTraceSource("SramWriteDone",
                            "Sram Buffer Write Complete",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceSramBufferWriteDone),
                            "ns3::OnChipBuffer::TracedCallback")
            .AddTraceSource("SramReadDone",
                            "Sram Buffer Read Complete",
                            MakeTraceSourceAccessor(&OnChipBuffer::m_traceSramBufferReadDone),
                            "ns3::OnChipBuffer::TracedCallback")

        ;
    
    return tid;
}

OnChipBuffer::Stats::Stats()
    : nAllocatedSramBuffer(0)
{
    NS_LOG_FUNCTION(this);
}

const OnChipBuffer::Stats&
OnChipBuffer::GetStats() const
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

void
OnChipBuffer::SetOnChipBufferSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_sramBufferSize = size;
}

uint32_t
OnChipBuffer::GetOnChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_sramBufferSize;
}

uint32_t
OnChipBuffer::GetNFreeOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_sramBufferNum - m_stats.nAllocatedSramBuffer;
}

uint32_t
OnChipBuffer::GetNAllocatedOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nAllocatedSramBuffer;
}

void 
OnChipBuffer::SetNTotalOnChipBuffer(uint32_t num)
{
    NS_LOG_FUNCTION(this);
    m_sramBufferNum = num;
}

uint32_t
OnChipBuffer::GetNTotalOnChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_sramBufferNum;
}

void
OnChipBuffer::Write(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    uint32_t bufferSize = GetOnChipBufferSize();
    uint32_t bufferOccupy = item->GetPacket()->GetSramBufferOccupy();
    NS_ASSERT_MSG(bufferOccupy > 0, "OnChipBuffer::Write: buffer count error");

    NS_ASSERT_MSG(m_stats.nAllocatedSramBuffer + bufferOccupy <= m_sramBufferNum, 
        "OnChipBuffer::Write: no more buffers");
    m_stats.nAllocatedSramBuffer += bufferOccupy;

    // set location
    item->GetPacket()->SetLocation(Packet::Location::SRAM);

    // trace write start
    m_traceSramBufferAlloc(GetObject<Node>());
    m_traceSramBufferWriteDone(bufferOccupy * bufferSize);
}

void
OnChipBuffer::Read(Ptr<QueueDiscItem> item, bool toPort)
{
    NS_LOG_FUNCTION(this);

    uint32_t bufferSize = GetOnChipBufferSize();
    uint32_t bufferOccupy = item->GetPacket()->GetSramBufferOccupy();

    NS_ASSERT_MSG(m_stats.nAllocatedSramBuffer >= bufferOccupy, 
        "OnChipBuffer::Read: buffer count error");
    m_stats.nAllocatedSramBuffer -= bufferOccupy;

    item->GetPacket()->SetSramBufferOccupy(0);
    item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);

    // trace read start
    m_traceSramBufferFree(GetObject<Node>());
    // trace read done, sram write finished immediately
    m_traceSramBufferReadDone(bufferOccupy * bufferSize);

    if (!m_readComplete.IsNull() && toPort) {
        m_readComplete(item);
    }
}

void
OnChipBuffer::SetReadCompleteCallback(ReadCompleteCallback func)
{
    NS_LOG_FUNCTION(this);
    m_readComplete = func;
}

} // namespace ns3