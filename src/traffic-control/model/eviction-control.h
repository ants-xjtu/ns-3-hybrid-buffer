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

    void CheckEviction();

    using EvictCallback = Callback<void>;
    void SetEvictCallback(EvictCallback func);
  private:
    virtual bool DoCheckEviction() = 0;
  protected:
    EvictCallback m_evict;
};

} // namespace ns3

#endif /* EVICTION_CONTROL_H */