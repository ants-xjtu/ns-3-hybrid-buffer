#ifndef DT_EVICTION_CONTROL_H
#define DT_EVICTION_CONTROL_H

#include "eviction-control.h"
#include "ns3/object.h"
#include "ns3/queue-item.h"
#include "switch-mmu.h"

#include <cstdint>
#include <vector>

namespace ns3 
{

using DTEvictionPriomap = std::array<double, SwitchMmu::MAX_PRIORITY_NUM>;

class DTEvictionControl : public EvictionControl
{
  public:
    static TypeId GetTypeId();

    DTEvictionControl();
    ~DTEvictionControl();

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    void SetPriorityAlpha(uint32_t prio, double alpha);
    double GetPriorityAlpha(uint32_t prio) const;

    void SetPriorityStopEvictTh(uint32_t prio, uint64_t th);
    uint64_t GetPriorityStopEvictTh(uint32_t prio) const;
  protected:
    void DoInitialize() override;
  private:
    bool DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted) override;

    uint32_t m_nPort;
    uint32_t m_nPriority;

    DTEvictionPriomap m_alphaPerPriority;
    DTEvictionPriomap m_stopEvictThPerPriority;
    std::vector<uint32_t> m_lastPort; // last send port, used in RR
};

std::ostream& operator<<(std::ostream& os, const DTEvictionPriomap& priomap);

std::istream& operator>>(std::istream& is, DTEvictionPriomap& priomap);

ATTRIBUTE_HELPER_HEADER(DTEvictionPriomap);

} // namespace ns3

#endif /* DT_EVICTION_CONTROL_H */