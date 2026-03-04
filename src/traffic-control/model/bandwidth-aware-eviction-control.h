#ifndef BANDWIDTH_AWARE_EVICTION_CONTROL_H
#define BANDWIDTH_AWARE_EVICTION_CONTROL_H

#include "eviction-control.h"
#include "traffic-manager.h"

#include "ns3/object.h"
#include "ns3/queue-item.h"

#include <cstdint>
#include <vector>

namespace ns3 
{

class BandwidthAwareEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    BandwidthAwareEvictionControl();
    ~BandwidthAwareEvictionControl();

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    void SetNWeight(uint32_t nWeight);
    uint32_t GetNWeight() const;

    void SetUpdateThreshold(uint64_t th);
    uint64_t GetUpdateThreshold() const;

    void SetPriorityDTEvictAlpha(uint32_t prio, double alpha);
    double GetPriorityDTEvictAlpha(uint32_t prio) const;

    void SetPriorityStopEvictTh(uint32_t prio, uint64_t th);
    uint64_t GetPriorityStopEvictTh(uint32_t prio) const;

    static const inline uint32_t DEFAULT_WEIGHT_NUM = 8;
    static const inline uint64_t DEFAULT_UPDATE_TH = 64L << 10; // 64KB
  protected:
    void DoInitialize() override;
  private:
    bool DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted) override;
    void UpdateWeight(uint32_t port, uint32_t prio, uint64_t arrivalBytes, uint64_t dequeueBytes);
    void ResetQuota();

    uint32_t m_nPort;
    uint32_t m_nPriority;

    uint32_t m_nWeight; // num of weight queues

    std::vector<uint64_t> m_LastRank; // last rank of each weight queue
    std::vector<uint32_t> m_quota;
    uint32_t m_lastWeight;

    std::vector<std::vector<uint64_t>> m_step;
    uint64_t m_maxRank;
    uint64_t m_minRank;

    uint64_t m_weightUpdateThreshold;

    FloatPriomap m_evictAlphaPerPriority;
    IntegerPriomap m_stopEvictThPerPriority;
};

} // namespace ns3

#endif /* BANDWIDTH_AWARE_EVICTION_CONTROL_H */