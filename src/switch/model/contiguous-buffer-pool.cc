#include <iostream>

#include "contiguous-buffer-pool.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"

namespace ns3 {
  NS_LOG_COMPONENT_DEFINE("ContiguousBufferPool");

  NS_OBJECT_ENSURE_REGISTERED(ContiguousBufferPool);

  TypeId
  ContiguousBufferPool::GetTypeId() {
    static TypeId tid = TypeId("ns3::ContiguousBufferPool")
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
                    MakeUintegerAccessor(&ContiguousBufferPool::m_buffer_num),
                    MakeUintegerChecker<uint64_t>(0, DEFAULT_MAX_ADDR));
                   
    return tid;
  }
  
  ContiguousBufferPool::ContiguousBufferPool()
    : m_offChipBuffer(nullptr),
      m_frontend(nullptr),
      m_memory_system(nullptr),
      m_clk(0)
  {
    NS_LOG_FUNCTION(this);

    m_free_buffer_pool.clear();
    m_assigned_buffers.clear();
  }

  ContiguousBufferPool::~ContiguousBufferPool() {
    NS_LOG_FUNCTION(this);
  }

  void
  ContiguousBufferPool::Setup() {
    NS_LOG_FUNCTION(this);

    //initial free buffer pool
    for (size_t i = 0; i < m_buffer_num; i++) {
      m_free_buffer_pool.emplace_back(i, 0, nullptr);
    }
    
    //reserve room for assigned buffer pool
    m_assigned_buffers.resize(m_buffer_num);
    
  }

  void
  ContiguousBufferPool::SetMemorySystem(Ramulator::IFrontEnd* frontend, Ramulator::IMemorySystem* memory_system) {
    NS_LOG_FUNCTION(this << frontend);
    NS_LOG_FUNCTION(this << memory_system);

    NS_ASSERT(frontend != nullptr);
    NS_ASSERT(memory_system != nullptr);
    
    m_frontend = frontend;
    m_memory_system = memory_system;
  }
  
  uint64_t
  ContiguousBufferPool::GetDramSize() const {
    NS_LOG_FUNCTION(this);
      
    return m_buffer_size * m_buffer_num;
  }

  void
  ContiguousBufferPool::SetDramSize(uint64_t dram_size) {
    NS_LOG_FUNCTION(this << dram_size);

    NS_ASSERT(dram_size % m_buffer_size == 0);
    
    m_buffer_num = dram_size / m_buffer_size;
  }
  
  uint64_t
  ContiguousBufferPool::GetDramRemain() const {
    NS_LOG_FUNCTION(this);

    uint64_t m_buffer_remain = m_free_buffer_pool.size();
    
    return m_buffer_remain * m_buffer_size;
  }
  
  uint64_t
  ContiguousBufferPool::GetDramOpsize() const {
    NS_LOG_FUNCTION(this);
    
    return HBM_ATOMIC_OPSIZE;
  }
  
  void
  ContiguousBufferPool::SetBufferSize(uint64_t buffer_size) {
    NS_LOG_FUNCTION(this << buffer_size);

    NS_ASSERT(GetDramSize() % buffer_size == 0);
    
    m_buffer_size = buffer_size;

    m_buffer_num = GetDramSize() / m_buffer_size;
  }

  uint64_t
  ContiguousBufferPool::GetBufferSize() const {
    NS_LOG_FUNCTION(this);

    return m_buffer_size;
  }
  
  void
  ContiguousBufferPool::SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer) {
    NS_LOG_FUNCTION(this << offChipBuffer);

    NS_ASSERT(offChipBuffer != nullptr);

    m_offChipBuffer = offChipBuffer;

    m_node = m_offChipBuffer->GetObject<Node>();
  }

  Ptr<OffChipBuffer>
  ContiguousBufferPool::GetOffChipBuffer() const {
    NS_LOG_FUNCTION(this);

    return m_offChipBuffer;
  }
  
  void
  ContiguousBufferPool::Write(Ptr<Packet> packet) {
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT(!m_free_buffer_pool.empty());

    uint64_t buffer_id, op_num;
    Alloc(packet, buffer_id, op_num);
    uint64_t base_addr = packet->GetDramStoredAddr();
    
    //std::cout << "dram reqs: " << op_num << " buffer id: " << buffer_id << std::endl;
    
    for (size_t i = 0; i < op_num; i++) {
      //TODO: send write request
      m_frontend->receive_external_requests(1, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, [this](Ramulator::Request& req) {
          m_offChipBuffer->SubtractWcacheUsed(HBM_ATOMIC_OPSIZE);

          int buffer_id = req.source_id;
          auto& buffer = m_assigned_buffers[buffer_id];
          Ptr<Packet> packet = buffer.packet;

          if (packet->GetLocation() == Packet::WCACHE) {
            // One part of packet is successfully written into dram
            packet->SetLocation(Packet::WRITINGTOOFFCHIPBUFFER);
          }

          //Note that the last request may write more bytes than the last piece of packet
          if (packet->GetDramStoredSize() >= packet->GetSize()) {
            //all write request has accessed dram, no one is canceled
            packet->SetLocation(Packet::OFFCHIPBUFFER);
          }
        });
    }
  }

  void
  ContiguousBufferPool::Read(Ptr<Packet> packet) {
    NS_LOG_FUNCTION(this);

    NS_ASSERT(!m_assigned_buffers.empty());

    uint64_t buffer_id, op_num;
    FindBuffer(packet, buffer_id, op_num);
    uint64_t base_addr = packet->GetDramStoredAddr();
    
    //std::cout << "dram reqs: " << op_num << " buffer id: " << buffer_id << std::endl;
    
    for (uint64_t i = 0; i < op_num; i++) {
      //TODO: send read request
      m_frontend->receive_external_requests(0, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, [this](Ramulator::Request& req){
        uint64_t buffer_id = req.source_id;
        
        //this request hits at write buffer
        if (req.depart - req.arrive == 1) {
          m_offChipBuffer->SubtractWcacheUsed(HBM_ATOMIC_OPSIZE);
        }
        
        Free(buffer_id);
      });
    }
  }

  void
  ContiguousBufferPool::Tick(uint64_t max_clk) {
    NS_LOG_FUNCTION(this << max_clk);

    NS_ASSERT(max_clk >= m_clk);

    if (max_clk > m_clk) {
      m_memory_system->tick();
      m_clk++;
    }
  }
  
  void
  ContiguousBufferPool::Alloc(Ptr<Packet> packet, uint64_t& buffer_id, uint64_t& ref_cnt) {
    NS_LOG_FUNCTION(this);

    //Step 1, allocate a new buffer 
    auto buffer = m_free_buffer_pool.front();
    m_free_buffer_pool.pop_front();

    //Step2, calculate number of operations
    uint64_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;
    uint64_t op_num = psize / HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0)
      op_num++;

    //Step3, setup the return value
    ref_cnt = op_num;
    buffer_id = buffer.buffer_id;

    //Step4, set reference count equal to number of operations
    //and set pointer to the packet
    buffer.ref_cnt = op_num;
    buffer.packet = packet;

    //Step5, save the physical address within the packet
    packet->SetDramStoredAddr(buffer_id * m_buffer_size);

    //Step6, move the buffer from free buffer pool to assigned buffers
    m_assigned_buffers[buffer_id] = buffer;
  }

  void
  ContiguousBufferPool::FindBuffer(Ptr<Packet> packet, uint64_t& buffer_id, uint64_t& ref_cnt) {
    NS_LOG_FUNCTION(this);

    auto addr = packet->GetDramStoredAddr();

    buffer_id = addr / m_buffer_size;
    
    uint64_t psize = packet->GetSize();
    uint64_t op_num = psize / HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0)
      op_num++;

    ref_cnt = op_num;
  }
  
  void
  ContiguousBufferPool::Free(uint64_t buffer_id) {
    NS_LOG_FUNCTION(this);

    //Step1, search for the buffer with buffer id
    auto& buffer = m_assigned_buffers[buffer_id];
    Ptr<Packet> packet = buffer.packet;
    
    //Step2, decrement reference count
    buffer.ref_cnt--;

    //Step3, free the buffer when reference count reaches 0
    if (buffer.ref_cnt == 0) {
      buffer.packet = nullptr;
      m_free_buffer_pool.emplace_front(buffer);
      //TODO: read complete call back
      m_offChipBuffer->ReadComplete(packet);
    }
  }
  
} //namespace ns3
