#ifndef DT_ADMISSION_CONTROL_H
#define DT_ADMISSION_CONTROL_H

#include "admission-control.h"

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3
{

class DTAdmissionControl : public AdmissionControl
{
  public:
    static TypeId GetTypeId();

    DTAdmissionControl();
    ~DTAdmissionControl();
  private:
    AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item) override;
};

} // namespace ns3

#endif /* DT_ADMISSION_CONTROL_H */