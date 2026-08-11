#ifndef DT_EVICTION_CONTROL_H
#define DT_EVICTION_CONTROL_H

#include "eviction-control.h"

#include "ns3/object.h"
#include "ns3/queue-item.h"

#include <cstdint>

namespace ns3
{

class DTEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    DTEvictionControl();
    ~DTEvictionControl();

    void SetUpdateThreshold(uint64_t th);
    uint64_t GetUpdateThreshold() const;

    static const inline uint64_t DEFAULT_UPDATE_TH = 64L << 10; // 64KB

  private:
    bool DoCheckEviction() override;
    bool DoCheckBandwidthAwareEviction();
    uint32_t ComputeWeight(uint64_t arrivalBytes, uint64_t dequeueBytes);

    uint64_t m_weightUpdateThreshold;
};

} // namespace ns3

#endif /* DT_EVICTION_CONTROL_H */