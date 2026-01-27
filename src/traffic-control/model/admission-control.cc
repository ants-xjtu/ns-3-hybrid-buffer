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

    if (res == AdmissionControl::AdmissionCheckResult::DROP) {
        item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
    } else if (res == AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM) {
        item->GetPacket()->SetLocation(Packet::Location::ONCHIPBUFFER);
    } else if (res == AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM) {
        item->GetPacket()->SetLocation(Packet::Location::OFFCHIPBUFFER);
    }

    return res;
}

}