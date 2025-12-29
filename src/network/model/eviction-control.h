#ifndef EVICTION_CONTROL_H
#define EVICTION_CONTROL_H

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/traced-callback.h"
#include <vector>

namespace ns3 
{

class EvictionControl : public Object
{
  public:
    static TypeId GetTypeId();

    void CheckEviction();

  private:
    virtual void DoCheckEviction(std::vector<uint64_t> &evictSet);
};

} // namespace ns3

#endif /* EVICTION_CONTROL_H */