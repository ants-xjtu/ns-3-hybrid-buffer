#ifndef OCCAMY_EVICTION_CONTROL_H
#define OCCAMY_EVICTION_CONTROL_H

#include "eviction-control.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"
#include "traffic-manager.h"

#include <cstdint>
#include <vector>

namespace ns3 
{

class OccamyEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    OccamyEvictionControl();
    ~OccamyEvictionControl();

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    void SetPriorityDTEvictAlpha(uint32_t prio, double alpha);
    double GetPriorityDTEvictAlpha(uint32_t prio) const;

    void SetPriorityStopEvictTh(uint32_t prio, uint64_t th);
    uint64_t GetPriorityStopEvictTh(uint32_t prio) const;
  protected:
    void DoInitialize() override;
  private:
    bool DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted) override;

    uint32_t m_nPort;
    uint32_t m_nPriority;

    FloatPriomap m_evictAlphaPerPriority;
    IntegerPriomap m_stopEvictThPerPriority;
    std::vector<uint32_t> m_lastPort; // last send port, used in RR
};

} // namespace ns3

#endif /* DT_EVICTION_CONTROL_H */