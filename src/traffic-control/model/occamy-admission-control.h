#ifndef OCCAMY_ADMISSION_CONTROL_H
#define OCCAMY_ADMISSION_CONTROL_H

#include "admission-control.h"
#include "traffic-manager.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3
{

class OccamyAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    OccamyAdmissionControl();
    ~OccamyAdmissionControl();

    void SetNPriority(uint32_t nPriority);
    uint32_t GetNPriority() const;

    void SetPriorityAlpha(uint32_t prio, double alpha);
    double GetPriorityAlpha(uint32_t prio) const;

    void SetPriorityWredTh(uint32_t prio, uint64_t th);
    uint64_t GetPriorityWredTh(uint32_t prio) const;
  protected:
    void DoInitialize() override;
  private:
    AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item) override;

    FloatPriomap m_alphaPerPriority;
    IntegerPriomap m_wredThPerPriority;

    uint32_t m_nPriority;
};

} // namespace ns3

#endif /* OCCAMY_ADMISSION_CONTROL_H */