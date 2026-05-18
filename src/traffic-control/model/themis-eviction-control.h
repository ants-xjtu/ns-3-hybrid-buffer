#ifndef THEMIS_EVICTION_CONTROL_H
#define THEMIS_EVICTION_CONTROL_H

#include "eviction-control.h"

namespace ns3
{

class ThemisEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    ThemisEvictionControl();
    ~ThemisEvictionControl() override;

  private:
    bool DoCheckEviction() override;
};

} // namespace ns3

#endif /* THEMIS_EVICTION_CONTROL_H */
