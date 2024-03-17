#ifndef BUFFERPOOL_H
#define BUFFERPOOL_H

#include "ns3/object.h"
#include "ns3/ptr.h"
#include "ns3/packet.h"

namespace ns3 {
  class BufferPool : public Object {
  public:
    static TypeId GetTypeId();
    ~BufferPool() override;
    /**
     * \brief Write one packet to the dram. Buffer pool should take charge of allocating buffers, 
     * setting parameters of the buffer, moving it into assigned buffer pool and eventually sending
     * write requests to underlying memory system.
     *
     * \param packet The packet going to be written-in.
     */
    virtual void Write(Ptr<Packet> packet) = 0;

    /**
     * \brief Read one packet from the dram. Buffer pool should take charge of freeing assigned
     * buffers, sending read requests and eventually restoring states of the buffer when it need to
     * be freed.
     *
     * \param packet The packet to be read.
     */
    virtual void Read(Ptr<Packet> packet) = 0;

    /**
     * \brief Get Dram size.
     *
     * \return Total Dram size.
     */
    virtual uint64_t GetDramSize() const = 0;

    /**
     * \brief Set Dram size.
     *
     * \prarm size Dram size need to be set.
     */
    virtual void SetDramSize(uint64_t size) = 0;

    /*
     * \brief Get unused dram size.
     *
     * \return dram remained size.
     */
    virtual uint64_t GetDramRemain() const = 0;

    /**
     * \brief Get the data width of one dram operation.
     *
     * \return Data width of one dram operation. 
     */
    virtual uint64_t GetDramOpsize() const = 0;

    /**
     * \brief Tick the underlying memory_system, this method is a wrapper of tick() of the underlying
     * memory system. Note: it invoke the tick() only once or does not invoke at all, based on whether
     * the parameter max_clk is greater than (tick once) or equal to (do nothing) the system clk. 
     * If max_clk is smaller than system clk, it is invalid.
     *
     * \param max_clk The max clock cycles that memory system can run ahead.
     */
    virtual void Tick(uint64_t max_clk) = 0;
  };

} //namespace ns3

#endif /* BUFFERPOOL_H */
