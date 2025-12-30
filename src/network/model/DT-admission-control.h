#ifndef DT_ADMISSION_CONTROL_H
#define DT_ADMISSION_CONTROL_H

#include "admission-control.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"
#include <cstdint>
#include <vector>

namespace ns3
{

class DTAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    DTAdmissionControl();
    ~DTAdmissionControl();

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

    std::vector<double> m_alphaPerPriority;
    std::vector<uint64_t> m_wredThPerPriority;

    uint32_t m_nPriority;
};

} // namespace ns3

#endif /* DT_ADMISSION_CONTROL_H */