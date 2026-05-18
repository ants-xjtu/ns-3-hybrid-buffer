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

AdmissionControl::AdmissionDecision
AdmissionControl::CheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    return DoCheckAdmission(item);
}

std::string
AdmissionControl::ToString(AdmissionCheckResult result)
{
    switch (result) {
        case AdmissionCheckResult::DROP:
            return "drop";
        case AdmissionCheckResult::ENQUEUE_SRAM:
            return "sram";
        case AdmissionCheckResult::ENQUEUE_DRAM:
            return "dram";
        default: break;
    }

    return "";
}

}
