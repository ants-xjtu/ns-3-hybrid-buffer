#ifndef BUFFERPOOL_H
#define BUFFERPOOL_H

#include <vector>

#include "ns3/object.h"
#include "ns3/ptr.h"
#include "ns3/packet.h"


namespace ns3 {
  class BufferPool : public Object {
  public:
    static TypeId GetTypeId();
    ~BufferPool() override;
    /**
     * \brief Assign a free buffer to a packet
     *
     * \returns Returns start address of the assigned buffer, returns -1 if any error occurs
     */
    virtual void Write(Ptr<Packet> packet) = 0;

    /**
     * \brief Returns an assigned buffer to the buffer pool
     *
     * \param addr Start address of the buffer going to be freed 
     */
    virtual void Read(Ptr<Packet> packet) = 0;


    virtual uint64_t GetDramSize() const = 0;


    virtual void SetDramSize(uint64_t size) = 0;

    
    virtual uint64_t GetDramRemain() const = 0;
  };

} //namespace ns3

#endif /* BUFFERPOOL_H */
