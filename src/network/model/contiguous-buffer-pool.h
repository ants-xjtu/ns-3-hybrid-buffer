#ifndef CONTIGUOUS_BUFFER_POOL_H
#define CONTIGUOUS_BUFFER_POOL_H

#include "buffer-pool.h"
#include "off-chip-buffer.h"

#include <ramulator/src/base/base.h>
#include <ramulator/src/base/config.h>
#include <ramulator/src/base/request.h>
#include <ramulator/src/frontend/frontend.h>
#include <ramulator/src/memory_system/memory_system.h>

#include "ns3/ptr.h"
#include "ns3/node.h"
#include "ns3/packet.h"

namespace ns3 
{
class BufferPool;
class OffChipBuffer;
class SwitchMmu;
  
class ContiguousBufferPool : public BufferPool 
{
  private:
    struct buffer 
    {
        uint64_t m_bufferId;
        uint64_t m_refCnt;
        Ptr<Packet> m_packet;
        buffer(uint64_t bufferId = 0, uint64_t refCnt = 0, Ptr<Packet> packet = nullptr)
            : m_bufferId(bufferId), 
            m_refCnt(refCnt), 
            m_packet(packet)
        {
        }
    };

    using buffer_t = struct buffer;
    using FreeBufferPool_t = std::list<buffer_t>;
    using AssignedBuffers_t = std::vector<buffer_t>;

    FreeBufferPool_t m_freeBufferPool; //<! Free buffer pool

    AssignedBuffers_t m_assignedBuffers; //<! Assigned buffers
    
    uint64_t m_bufferSize; //!< Size of one buffer(unit: byte)

    uint64_t m_bufferNum; //!< Number of total buffers

    static const uint64_t DEFAULT_BUFFER_SIZE = 2 << (10L); //<! Default buffer size is 2kB

    static const uint64_t DEFAULT_BUFFER_NUM = 2 << (20L); //<! Default amount of buffers is 2MB, thus the total size of buffer pool is 4GB

    static const uint64_t DEFAULT_MAX_ADDR = 4L << 30L; //<! Default buffer pool size is 4GB

    static const uint32_t HBM_ATOMIC_OPSIZE = 32; //<! one atomic operation data size is 32B 
    
    Ptr<OffChipBuffer> m_offChipBuffer; //<! Ptr to off chip buffer owing this buffer pool

    Ptr<Node> m_node; //<! Ptr to node that this buffer pool attached to
    
    Ramulator::IFrontEnd* m_frontend; //<! Ptr to frontend of HBM
    
    Ramulator::IMemorySystem* m_memorySystem; //<! Ptr to memory system of HBM 
  public:
    /**
     * \brief Get the TypeId.
     *
     * \return The TypeId for this class.
     */
    static TypeId GetTypeId();

    /**
     * \brief Construct a Contiguous Buffer Pool.
     */
    ContiguousBufferPool();

    /**
     * \brief Destroy a Contiguous Buffer Pool.
     */
    ~ContiguousBufferPool() override;

    /**
     * \brief Setup the buffer pool, initialize free buffer pool.
     */
    void Setup();

    /**
     * \brief Setup underlying memory system.
     * 
     * \param frontend frontend of memory system
     * \param memorySystem actual memory system
     */
    void SetMemorySystem(Ramulator::IFrontEnd* frontend, Ramulator::IMemorySystem* memorySystem);
    
    /**
     * \brief Set Dram size.
     *
     * \prarm size Dram size need to be set.
     */
    void SetDramSize(uint64_t dramSize) override;

    /**
     * \brief Get Dram size.
     *
     * \return Total Dram size.
     */
    uint64_t GetDramSize() const override;

    /**
     * \brief Set size of one fixed buffer.
     *
     * \param size Buffer size need to be set.
     */
    void SetBufferSize(uint64_t bufferSize);

    /**
     * \brief Get size of one fixed buffer.
     *
     * \return Size of one buffer.
     */
    uint64_t GetBufferSize() const;

    /*
     * \brief Get unused dram size.
     *
     * \return dram remained size.
     */
    uint64_t GetDramRemain() const override;

    /**
     * \brief Get the data width of one dram operation.
     *
     * \return Data width of one dram operation. 
     */
    uint64_t GetDramOpsize() const override;

    /**
     * \brief Set the off chip buffer that this buffer pool should be attached to.
     *
     * \parm offChipBuffer The off chip buffer that this buffer pool will be attached to. 
     */
    void SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer);

    /**
     * \brief Get the off chip buffer.
     *
     * \return The off chip buffer that this buffer pool has been attached to.
     */
    Ptr<OffChipBuffer> GetOffChipBuffer() const;
    
    /**
     * \brief Write one packet to the dram. Buffer pool should take charge of allocating buffers, 
     * setting parameters of the buffer, moving it into assigned buffer pool and eventually sending
     * write requests to underlying memory system.
     *
     * \param packet The packet going to be written-in.
     */
    void Write(Ptr<Packet> packet) override;

    /**
     * \brief Read one packet from the dram. Buffer pool should take charge of freeing assigned
     * buffers, sending read requests and eventually restoring states of the buffer when it need to
     * be freed.
     *
     * \param packet The packet to be read.
     */
    void Read(Ptr<Packet> packet) override;


    Time GetCurrentTime() const override;
  private:
    /** 
     * \brief Allocate a new buffer from free buffer pool, calculate number of requests to be sent,
     * set proper parameters of new allocated buffer, save dram stored address within the packet
     * and move this buffer finally to assigned buffer pool.
     *
     * \param[in] packet. The write-in packet.
     * \param[out] bufferId The unique id of new allocated buffer.
     * \param[out] refCnt Reference count of new allocated buffer, it should be equal to the 
     * number of requests going to be sent that is calculated before.
     */
    void Alloc(Ptr<Packet> packet, uint64_t& bufferId, uint64_t& refCnt);

    /**
     * \brief Free a buffer. First decrement the reference count of this buffer, when it reaches 0,
     * which means the whole packet realted to this buffer has been read out, restore the parameter
     * of this buffer and move it to free buffer pool. Finally, make a callback to inform the upper
     * layer switch that a former packet read is complete.
     *
     * \param[in] bufferId The unique id of buffer need to be freed. 
     */ 
    void Free(uint64_t bufferId, bool hitWriteBuffer);

    /**
     * \brief Find the buffer that a given packet related to.
     * 
     * \param[in] packet Related packet.
     * \param[out] bufferId The unique id of the buffer the given packet is stored.
     * \param[out] refCnt Number of operations of this packet.
     */
    void FindBuffer(Ptr<Packet> packet, uint64_t& bufferId, uint64_t& refCnt);

    /**
     * OffChipBuffer Read Complete trace source
     */
    TracedCallback<Ptr<const Packet>> m_traceDramReadComplete;

    /**
     * OffChipBuffer Write Complete trace source
     */
    TracedCallback<Ptr<const Packet>> m_traceDramWriteComplete;

    /**
     * OffChipBuffer WCache Read Complete trace source.
     */
    TracedCallback<Ptr<const Packet>> m_traceWcacheReadComplete;
};  
} //namespace ns3

#endif /* CONTIGUOUS_BUFFER_POOL_H */
