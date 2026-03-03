#ifndef BANDWIDTH_AWARE_ADMISSION_CONTROL_H
#define BANDWIDTH_AWARE_ADMISSION_CONTROL_H

#include "admission-control.h"
#include "traffic-manager.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3
{

class BandwidthAwareAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    BandwidthAwareAdmissionControl();
    ~BandwidthAwareAdmissionControl();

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

    FloatPriomap m_dtAlphaPerPriority;
    FloatPriomap m_evictAlphaPerPriority;
    IntegerPriomap m_wredThPerPriority;

    uint32_t m_nPriority;
};

} // namespace ns3

#endif /* BANDWIDTH_AWARE_ADMISSION_CONTROL_H */