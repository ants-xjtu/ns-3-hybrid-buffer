#include <iostream>

#include "contiguous-buffer-pool.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/simulator.h"

static uint64_t PacketNum = 0;

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("ContiguousBufferPool");

NS_OBJECT_ENSURE_REGISTERED(ContiguousBufferPool);

TypeId
ContiguousBufferPool::GetTypeId() 
{
    static TypeId tid = 
        TypeId("ns3::ContiguousBufferPool")
            .SetParent<BufferPool>()
            .SetGroupName("Network")
            .AddConstructor<ContiguousBufferPool>()
            .AddAttribute("BufferSize",
                        "The size of one buffer that can be allocated",
                        UintegerValue(static_cast<uint64_t>(DEFAULT_BUFFER_SIZE)),
                        MakeUintegerAccessor(&ContiguousBufferPool::GetBufferSize,
                                            &ContiguousBufferPool::SetBufferSize),
                        MakeUintegerChecker<uint64_t>(0, DEFAULT_MAX_ADDR))
            .AddAttribute("BufferNum",
                        "The number of buffers in this buffer pool",
                        UintegerValue(static_cast<uint64_t>(DEFAULT_BUFFER_NUM)),
                        MakeUintegerAccessor(&ContiguousBufferPool::m_bufferNum),
                        MakeUintegerChecker<uint64_t>(0, DEFAULT_MAX_ADDR))
            .AddTraceSource("DramReadComplete",
                            "A packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&ContiguousBufferPool::m_traceDramReadComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramWriteComplete",
                            "A packet has been written into the DRAM",
                            MakeTraceSourceAccessor(&ContiguousBufferPool::m_traceDramWriteComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("WCacheReadComplete",
                            "A part of Packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&ContiguousBufferPool::m_traceWcacheReadComplete),
                            "ns3::Packet::TracedCallback")
    ;

    return tid;
}

ContiguousBufferPool::ContiguousBufferPool()
    : m_offChipBuffer(nullptr),
    m_node(nullptr),
    m_memorySystem(nullptr)
{
    NS_LOG_FUNCTION(this);

    m_freeBufferPool.clear();
    m_assignedBuffers.clear();
}

ContiguousBufferPool::~ContiguousBufferPool() 
{
    NS_LOG_FUNCTION(this);
}

void
ContiguousBufferPool::Setup() 
{
    NS_LOG_FUNCTION(this);

    //initial free buffer pool
    for (size_t i = 0; i < m_bufferNum; i++) 
    {
        m_freeBufferPool.emplace_back(i, 0, nullptr);
    }

    //reserve room for assigned buffer pool
    m_assignedBuffers.resize(m_bufferNum);
}

void
ContiguousBufferPool::SetMemorySystem(Ptr<MemorySystem> memorySystem) 
{
    NS_LOG_FUNCTION(this << memorySystem);

    NS_ASSERT(memorySystem != nullptr);

    m_memorySystem = memorySystem;
}

uint64_t
ContiguousBufferPool::GetDramSize() const 
{
    NS_LOG_FUNCTION(this);
        
    return m_bufferSize * m_bufferNum;
}

void
ContiguousBufferPool::SetDramSize(uint64_t dramSize) 
{
    NS_LOG_FUNCTION(this << dramSize);

    NS_ASSERT(dramSize % m_bufferSize == 0);

    m_bufferNum = dramSize / m_bufferSize;
}

uint64_t
ContiguousBufferPool::GetDramRemain() const 
{
    NS_LOG_FUNCTION(this);

    return m_freeBufferPool.size() * m_bufferSize;
}

uint64_t
ContiguousBufferPool::GetDramOpsize() const 
{
    NS_LOG_FUNCTION(this);

    return HBM_ATOMIC_OPSIZE;
}

void
ContiguousBufferPool::SetBufferSize(uint64_t bufferSize) 
{
    NS_LOG_FUNCTION(this << bufferSize);

    NS_ASSERT(GetDramSize() % bufferSize == 0);

    m_bufferSize = bufferSize;

    m_bufferNum = GetDramSize() / m_bufferSize;
}

uint64_t
ContiguousBufferPool::GetBufferSize() const 
{
    NS_LOG_FUNCTION(this);

    return m_bufferSize;
}

void
ContiguousBufferPool::SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer) 
{
    NS_LOG_FUNCTION(this << offChipBuffer);

    NS_ASSERT(offChipBuffer != nullptr);

    m_offChipBuffer = offChipBuffer;
}

Ptr<OffChipBuffer>
ContiguousBufferPool::GetOffChipBuffer() const 
{
    NS_LOG_FUNCTION(this);

    return m_offChipBuffer;
}

void 
ContiguousBufferPool::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT(node != nullptr);

    m_node = node;
}

void
ContiguousBufferPool::WriteCallback(Ramulator::Request& req) {
    NS_LOG_FUNCTION(this);

    m_offChipBuffer->SubtractWcacheUsed(HBM_ATOMIC_OPSIZE);
        
    int buffer_id = req.source_id;
    auto& buffer = m_assignedBuffers[buffer_id];
    Ptr<Packet> packet = buffer.m_packet;
        
    m_traceDramWriteComplete(packet, m_node);
            
    if (packet->GetLocation() == Packet::WCACHE) 
    {
        // One part of packet is successfully written into dram
        packet->SetLocation(Packet::WRITINGTOOFFCHIPBUFFER);
    }

    //Note that the last request may write more bytes than the last piece of packet
    if (packet->GetDramStoredSize() >= packet->GetSize()) 
    {
        //all write request has accessed dram, no one is canceled
        packet->SetLocation(Packet::OFFCHIPBUFFER);
    }

} 

void
ContiguousBufferPool::Write(Ptr<Packet> packet) 
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT(!m_freeBufferPool.empty());

    uint64_t buffer_id, op_num;
    Alloc(packet, buffer_id, op_num);
    uint64_t base_addr = packet->GetDramStoredAddr();
    
    // std::cout << packet->GetUid() << " Alloc. OpNum: " << op_num << std::endl;
    for (size_t i = 0; i < op_num; i++) 
    {
        //TODO: send write request
        m_memorySystem->Send(1, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, [this](Ramulator::Request& req) {
            Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                                &ContiguousBufferPool::WriteCallback,
                                this,
                                req);
        });
    }
}

void
ContiguousBufferPool::ReadCallback(Ramulator::Request& req) 
{
    NS_LOG_FUNCTION(this);

    uint64_t buffer_id = req.source_id;
    bool hit_write_buffer = false;

    //this request hits at write buffer
    if (req.depart == req.arrive) 
    {
        hit_write_buffer = true;
    }

    uint64_t delay = m_memorySystem->GetCurrentTime() - req.arrive; 
    uint64_t actualEnd = req.depart;

    Free(buffer_id, hit_write_buffer, delay, actualEnd);
}

void
ContiguousBufferPool::Read(Ptr<Packet> packet) 
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT(!m_assignedBuffers.empty());

    uint64_t buffer_id, op_num;
    FindBuffer(packet, buffer_id, op_num);
    uint64_t base_addr = packet->GetDramStoredAddr();
    packet->SetReadStart(m_memorySystem->GetCurrentTime());

    for (uint64_t i = 0; i < op_num; i++) 
    {
        //TODO: send read request
        m_memorySystem->Send(0, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, [this](Ramulator::Request& req) {
            if (req.depart == req.arrive) {
                ReadCallback(req);
            } else {
                Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                                &ContiguousBufferPool::ReadCallback,
                                this,
                                req);            
            }
        });
    }
}

Time
ContiguousBufferPool::GetCurrentTime() const 
{
    NS_LOG_FUNCTION(this);

    return TimeStep(m_memorySystem->GetCurrentTime());
}

void
ContiguousBufferPool::Alloc(Ptr<Packet> packet, uint64_t& bufferId, uint64_t& refCnt) 
{
    NS_LOG_FUNCTION(this);

    //Step 1, allocate a new buffer 
    auto buffer = m_freeBufferPool.front();
    m_freeBufferPool.pop_front();

    //Step2, calculate number of operations
    uint64_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t op_num = psize / HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0)
    {
        op_num++;
    }
    PacketNum++;
    // std::cout << packet->GetUid() << " Alloc. Time: " << Simulator::Now()
    // << "TotalPacket Num:" << PacketNum << std::endl;

    //Step3, setup the return value
    refCnt = op_num;
    bufferId = buffer.m_bufferId;

    //Step4, set reference count equal to number of operations
    //and set pointer to the packet
    buffer.m_refCnt = op_num;
    buffer.m_packet = packet;

    //Step5, save the physical address within the packet
    packet->SetDramStoredAddr(bufferId * m_bufferSize);

    //Step6, move the buffer from free buffer pool to assigned buffers
    m_assignedBuffers[bufferId] = buffer;
}

void
ContiguousBufferPool::FindBuffer(Ptr<Packet> packet, uint64_t& bufferId, uint64_t& refCnt) 
{
    NS_LOG_FUNCTION(this);

    auto addr = packet->GetDramStoredAddr();

    NS_ASSERT(addr % m_bufferSize == 0);

    bufferId = addr / m_bufferSize;

    uint64_t psize = packet->GetSize();
    uint64_t op_num = psize / HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0) 
    {
        op_num++;
    }

    refCnt = op_num;
}

void
ContiguousBufferPool::Free(uint64_t bufferId, bool hitWriteBuffer, uint64_t delay, uint64_t actualEnd) 
{
    NS_LOG_FUNCTION(this);

    //Step1, search for the buffer with buffer id
    auto& buffer = m_assignedBuffers[bufferId];
    Ptr<Packet> packet = buffer.m_packet;

    if (hitWriteBuffer) 
    {
        m_offChipBuffer->SubtractWcacheUsed(HBM_ATOMIC_OPSIZE);
        m_traceWcacheReadComplete(packet, m_node);
    }
    else 
    {
        m_traceDramReadComplete(packet, m_node);
    }

    //Step2, decrement reference count
    if (buffer.m_refCnt > 0) {
        buffer.m_refCnt--;
    }

    packet->AddPerReqDelay(actualEnd - packet->GetReadStart());

    //Step3, free the buffer when reference count reaches 0
    if (buffer.m_refCnt == 0) 
    {
        PacketNum --;
        // std::cout << packet->GetUid() << " Free. Time: " << Simulator::Now()
        // << "TotalPacket Num:" << PacketNum << std::endl;
        buffer.m_packet = nullptr;
        m_freeBufferPool.emplace_front(buffer);
        packet->SetReadDelay(delay);
        packet->SetReadEnd(m_memorySystem->GetCurrentTime());
        packet->SetActualReadEnd(actualEnd);

        //TODO: read complete call back
        m_offChipBuffer->ReadComplete(packet);
    }
}
} //namespace ns3
