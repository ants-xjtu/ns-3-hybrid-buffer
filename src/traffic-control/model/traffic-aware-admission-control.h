#ifndef TRAFFIC_AWARE_ADMISSION_CONTROL_H
#define TRAFFIC_AWARE_ADMISSION_CONTROL_H

#include "admission-control.h"
#include "switch-mmu.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3
{

class TrafficAwareAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    TrafficAwareAdmissionControl();
    ~TrafficAwareAdmissionControl();

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    void SetDTPriorityAlpha(uint32_t prio, double alpha);
    double GetDTPriorityAlpha(uint32_t prio) const;

    void SetEvictPriorityAlpha(uint32_t prio, double alpha);
    double GetEvictPriorityAlpha(uint32_t prio) const;

    void SetPriorityWredTh(uint32_t prio, uint64_t th);
    uint64_t GetPriorityWredTh(uint32_t prio) const;
  protected:
    void DoInitialize() override;
  private:
    AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item) override;

    MmuFloatPriomap m_dtAlphaPerPriority;
    MmuFloatPriomap m_evictAlphaPerPriority;
    MmuIntegerPriomap m_wredThPerPriority;

    uint32_t m_nPriority;
};

} // namespace ns3

#endif /* TRAFFIC_AWARE_ADMISSION_CONTROL */