#ifndef OCCAMY_ADMISSION_CONTROL_H
#define OCCAMY_ADMISSION_CONTROL_H

#include "admission-control.h"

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

  private:
    AdmissionDecision DoCheckAdmission(Ptr<QueueDiscItem> item) override;
};

} // namespace ns3

#endif /* OCCAMY_ADMISSION_CONTROL_H */
