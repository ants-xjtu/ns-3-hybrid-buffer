#ifndef CONTIGUOUS_BUFFER_POOL_H
#define CONTIGUOUS_BUFFER_POOL_H

#include "ns3/buffer-pool.h"
#include "off-chip-buffer.h"

#include <ramulator/src/base/base.h>
#include <ramulator/src/base/config.h>
#include <ramulator/src/base/request.h>
#include <ramulator/src/frontend/frontend.h>
#include <ramulator/src/memory_system/memory_system.h>

#include "ns3/ptr.h"
#include "ns3/node.h"
#include "ns3/packet.h"

namespace ns3 {
  class BufferPool;
  class OffChipBuffer;

  class ContiguousBufferPool : public BufferPool {
  private:
    struct buffer {
      uint64_t buffer_id;
      uint64_t ref_cnt;
      Ptr<Packet> packet;
      buffer(uint64_t id = 0, uint64_t ref = 0, Ptr<Packet> p = nullptr)
        : buffer_id(id), ref_cnt(ref), packet(p)
      {}
    };

    using buffer_t = struct buffer;
    using FreeBufferPool_t = std::vector<buffer_t>;
    using AssignedBuffers_t = std::unordered_map<uint64_t, buffer_t>;

    FreeBufferPool_t m_free_buffer_pool; //<! Free buffer pool

    AssignedBuffers_t m_assigned_buffers; //<! Assigned buffers
    
    uint64_t m_buffer_size; //!< Size of one buffer(unit: byte)

    uint64_t m_buffer_num; //!< Number of total buffers
    
    //uint64_t m_buffer_used; //!< Number of used buffers

    static const uint64_t DEFAULT_BUFFER_SIZE = 2 << (10L); //<! Default buffer size is 2kB

    static const uint64_t DEFAULT_BUFFER_NUM = 2 << (20L); //<! Default amount of buffers is 2MB, thus the total size of buffer pool is 4GB

    static const uint64_t DEFAULT_MAX_ADDR = 4L << 30L; //<! Default buffer pool size is 4GB

    static const uint64_t HBM_ATOMIC_OPSIZE = 32;
    
    Ptr<OffChipBuffer> m_offChipBuffer; //<! Ptr to off chip buffer owing this buffer pool

    Ptr<Node> m_node; //<! Ptr to node that this buffer pool attached to
    
    Ramulator::IFrontEnd* m_frontend;
    Ramulator::IMemorySystem* m_memorysystem;
    
  public:
    static TypeId GetTypeId();
      
    ContiguousBufferPool();

    ~ContiguousBufferPool() override;

    void Setup();

    void SetDramSize(uint64_t size) override;

    uint64_t GetDramSize() const override;

    void SetBufferSize(uint64_t size);

    uint64_t GetBufferSize() const;

    uint64_t GetDramRemain() const override;

    void SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer);
    
    void Write(Ptr<Packet> packet) override;

    void Read(Ptr<Packet> packet) override;

  private:
    void Alloc(Ptr<Packet> packet, uint64_t& buffer_id, uint64_t& ref_cnt);

    void Free(uint64_t buffer_id);

    void FindBuffer(Ptr<Packet> packet, uint64_t& buffer_id, uint64_t& ref_cnt);
  };
  
} //namespace ns3

#endif /* CONTIGUOUS_BUFFER_POOL_H */
