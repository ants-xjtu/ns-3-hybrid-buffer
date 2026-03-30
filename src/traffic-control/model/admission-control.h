#ifndef ADMISSION_CONTROL_H
#define ADMISSION_CONTROL_H

#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"

namespace ns3 
{

class AdmissionControl : public Object
{
  public:
    enum AdmissionCheckResult 
    {
        DROP,
        ENQUEUE_SRAM,
        ENQUEUE_DRAM,
    };

    static std::string ToString(AdmissionCheckResult result);
  public:
    static TypeId GetTypeId();

    AdmissionCheckResult CheckAdmission(Ptr<QueueDiscItem> item);
  private:
    virtual AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item) = 0;
};

} // namespace ns3

#endif /* ADMISSION_CONTROL_H */