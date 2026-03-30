#ifndef DT_EVICTION_CONTROL_H
#define DT_EVICTION_CONTROL_H

#include "eviction-control.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"

namespace ns3 
{

class DTEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    DTEvictionControl();
    ~DTEvictionControl();
  private:
    bool DoCheckEviction() override;
};

} // namespace ns3

#endif /* DT_EVICTION_CONTROL_H */