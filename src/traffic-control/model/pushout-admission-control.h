#ifndef PUSHOUT_ADMISSION_CONTROL_H
#define PUSHOUT_ADMISSION_CONTROL_H

#include "admission-control.h"

namespace ns3
{

class PushoutAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    PushoutAdmissionControl();
    ~PushoutAdmissionControl() override;

  private:
    AdmissionDecision DoCheckAdmission(Ptr<QueueDiscItem> item) override;
};

} // namespace ns3

#endif /* PUSHOUT_ADMISSION_CONTROL_H */
