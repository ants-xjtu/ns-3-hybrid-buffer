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
      m_memorysystem(nullptr),
  {
    NS_LOG_FUNCTION(this);

    m_free_buffer_pool.clear();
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

    for (size_t i = 0; i < op_num; i++) {
      //TODO: send write request
    }
    
  }

  void
  ContiguousBufferPool::Read(Ptr<Packet> packet) {
    NS_LOG_FUNCTION(this);

    NS_ASSERT(!m_assigned_buffers.empty());

    uint64_t buffer_id, op_num;
    FindBuffer(packet, buffer_id, op_num);

    for (uint64_t i = 0; i < op_num; i++) {
      //TODO: send read request
    }
  }

  void
  ContiguousBufferPool::Alloc(Ptr<Packet> packet, uint64_t& buffer_id, uint64_t& ref_cnt) {
    NS_LOG_FUNCTION(this);

    auto buffer = m_free_buffer_pool.back();
    m_free_buffer_pool.pop_back();

    uint64_t psize = packet->GetSize();
    uint64_t op_num = psize % HBM_ATOMIC_OPSIZE;
    if (psize % HBM_ATOMIC_OPSIZE != 0)
      op_num++;

    ref_cnt = op_num;
    buffer_id = buffer.buffer_id;
    
    buffer.ref_cnt = op_num;
    buffer.packet = packet;

    packet->SetDramStoredAddr(buffer_id * m_buffer_size);
    
    m_assigned_buffers.insert({buffer_id, buffer});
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

    auto it = m_assigned_buffers.find(buffer_id);

    buffer_t& buffer = it->second;
    buffer.ref_cnt--;
    if (buffer.ref_cnt == 0) {
      m_assigned_buffers.erase(it);
      buffer.packet = nullptr;
      buffer.ref_cnt = 0;
      m_free_buffer_pool.push_back(buffer);
      //TODO: schedule a event
    }
    
  }
  
} //namespace ns3
