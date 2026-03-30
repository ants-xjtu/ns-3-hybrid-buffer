#ifndef BANDWIDTH_AWARE_EVICTION_CONTROL_H
#define BANDWIDTH_AWARE_EVICTION_CONTROL_H

#include "eviction-control.h"

#include "ns3/object.h"
#include "ns3/queue-item.h"

#include <cstdint>

namespace ns3 
{

class BandwidthAwareEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    BandwidthAwareEvictionControl();
    ~BandwidthAwareEvictionControl();

    void SetUpdateThreshold(uint64_t th);
    uint64_t GetUpdateThreshold() const;

    static const inline uint64_t DEFAULT_UPDATE_TH = 64L << 10; // 64KB
  protected:
    void DoInitialize() override;
  private:
    bool DoCheckEviction() override;
    uint32_t ComputeWeight(uint32_t id, uint64_t arrivalBytes, uint64_t dequeueBytes);

    uint64_t m_weightUpdateThreshold;
};

} // namespace ns3

#endif /* BANDWIDTH_AWARE_EVICTION_CONTROL_H */