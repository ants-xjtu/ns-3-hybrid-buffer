#ifndef OCCAMY_EVICTION_CONTROL_H
#define OCCAMY_EVICTION_CONTROL_H

#include "eviction-control.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"

namespace ns3 
{

class OccamyEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    OccamyEvictionControl();
    ~OccamyEvictionControl();
  protected:
    void DoInitialize() override;
  private:
    bool DoCheckEviction() override;
};

} // namespace ns3

#endif /* DT_EVICTION_CONTROL_H */