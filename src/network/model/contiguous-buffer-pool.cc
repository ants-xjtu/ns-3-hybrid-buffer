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
      .SetGroupName("network")
      .AddConstructor<OffChipBuffer>()
      .AddAttribute("BufferSize",
                    "The size of one buffer that can be allocated",
                    UintegerValue(static_cast<int64_t>(DEFAULT_BUFFER_SIZE)),
                    MakeUintegerAccessor(&ContiguousBufferPool::GetBufferSize,
                                        &ContiguousBufferPool::SetBufferSize),
                    MakeUintegerChecker<int64_t>(0, DEFAULT_MAX_ADDR))
      .AddAttribute("BufferNum",
                    "The number of buffers in this buffer pool",
                    UintegerValue(static_cast<int64_t>(DEFAULT_BUFFER_SIZE)),
                    MakeUintegerAccessor(&ContiguousBufferPool::m_buffer_num),
                    MakeUintegerChecker<int64_t>(0, DEFAULT_MAX_ADDR));
                   
    return tid;
  }
  
  ContiguousBufferPool::ContiguousBufferPool()
    : m_offChipBuffer(nullptr),
      m_frontend(nullptr),
      m_memory_system(nullptr)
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

    for (size_t i = 0; i < m_buffer_num; i++) {
      m_free_buffer_pool.emplace_back(m_buffer_num - (i + 1), 0, nullptr);
    }

    m_assigned_buffers.resize(m_buffer_num);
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
  
  void
  ContiguousBufferPool::Write(Ptr<Packet> packet) {
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT(!m_free_buffer_pool.empty());

    uint64_t buffer_id, op_num;
    Alloc(packet, buffer_id, op_num);
    uint64_t base_addr = buffer_id * m_buffer_size;
    
    for (size_t i = 0; i < op_num; i++) {
      //TODO: send write request
      m_frontend->receive_external_requests(1, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, nullptr);
    }
  }

  void
  ContiguousBufferPool::Read(Ptr<Packet> packet) {
    NS_LOG_FUNCTION(this);

    NS_ASSERT(!m_assigned_buffers.empty());

    uint64_t buffer_id, op_num;
    FindBuffer(packet, buffer_id, op_num);
    uint64_t base_addr = packet->GetDramStoredAddr();
    
    for (uint64_t i = 0; i < op_num; i++) {
      //TODO: send read request
      m_frontend->receive_external_requests(0, base_addr + i * HBM_ATOMIC_OPSIZE, buffer_id, [this](Ramulator::Request& req){
        uint64_t buffer_id = req.source_id;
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
    auto buffer = m_free_buffer_pool.back();
    m_free_buffer_pool.pop_back();

    //Step2, calculate number of operations
    uint64_t psize = packet->GetSize();
    uint64_t op_num = psize % HBM_ATOMIC_OPSIZE;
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
    uint64_t op_num = psize % HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0)
      op_num++;

    ref_cnt = op_num;
  }
  
  void
  ContiguousBufferPool::Free(uint64_t buffer_id) {
    NS_LOG_FUNCTION(this);

    //Step1, search for the buffer with buffer id
    auto& buffer = m_assigned_buffers[buffer_id];

    //Step2, decrement reference count
    buffer.ref_cnt--;

    //Step3, free the buffer when reference count reaches 0
    if (buffer.ref_cnt == 0) {
      Ptr<Packet> packet = buffer.packet;
      buffer.packet = nullptr;
      m_free_buffer_pool.emplace_back(buffer);
      //TODO: read complete call back
      m_offChipBuffer->ReadComplete(packet);
    }
  }
  
} //namespace ns3
