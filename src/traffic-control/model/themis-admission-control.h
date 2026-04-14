#ifndef THEMIS_ADMISSION_CONTROL_H
#define THEMIS_ADMISSION_CONTROL_H

#include "admission-control.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3
{

class ThemisAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    ThemisAdmissionControl();
    ~ThemisAdmissionControl();

  private:
    AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item) override;
};

} // namespace ns3

#endif /* THEMIS_ADMISSION_CONTROL_H */
