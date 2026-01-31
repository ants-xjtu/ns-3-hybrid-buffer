#include "admission-control.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("AdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(AdmissionControl);

TypeId
AdmissionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::AdmissionControl")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
    ;

    return tid;
}

AdmissionControl::AdmissionCheckResult
AdmissionControl::CheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);
    AdmissionCheckResult res =  DoCheckAdmission(item);
    return res;
}

}