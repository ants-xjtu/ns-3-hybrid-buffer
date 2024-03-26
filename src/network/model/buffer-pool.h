#ifndef BUFFERPOOL_H
#define BUFFERPOOL_H

#include "ns3/object.h"
#include "ns3/ptr.h"
#include "ns3/packet.h"
#include "ns3/nstime.h"

namespace ns3 
{
class BufferPool : public Object 
{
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
    virtual void SetDramSize(uint64_t dramSize) = 0;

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


    virtual Time GetCurrentTime() const = 0;
};
} //namespace ns3

#endif /* BUFFERPOOL_H */
