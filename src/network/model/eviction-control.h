#ifndef EVICTION_CONTROL_H
#define EVICTION_CONTROL_H

#include "ns3/object.h"
#include "ns3/queue-item.h"

namespace ns3 
{

class EvictionControl : public Object
{
  public:
    static TypeId GetTypeId();

    bool CheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted);

  private:
    virtual bool DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted) = 0;
};

} // namespace ns3

#endif /* EVICTION_CONTROL_H */