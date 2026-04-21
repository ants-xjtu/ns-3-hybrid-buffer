#ifndef PUSHOUT_EVICTION_CONTROL_H
#define PUSHOUT_EVICTION_CONTROL_H

#include "eviction-control.h"

namespace ns3
{

class PushoutEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    PushoutEvictionControl();
    ~PushoutEvictionControl() override;

    static const inline uint32_t DEFAULT_LOW_FREE_SRAM_BUFFERS = 64;

  private:
    bool DoCheckEviction() override;

    uint32_t m_lowFreeSramBuffers;
};

} // namespace ns3

#endif /* PUSHOUT_EVICTION_CONTROL_H */
