#include "occamy-admission-control.h"

#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/log.h"

#include <cstdint>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("OccamyAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(OccamyAdmissionControl);

TypeId
OccamyAdmissionControl::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OccamyAdmissionControl")
            .SetParent<AdmissionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<OccamyAdmissionControl>();
    return tid;
}

OccamyAdmissionControl::OccamyAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

OccamyAdmissionControl::~OccamyAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

AdmissionControl::AdmissionDecision
OccamyAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(onChipBuffer, "OccamyAdmissionControl::DoCheckAdmission: on-chip buffer not set");
    NS_ASSERT_MSG(voqManager, "OccamyAdmissionControl::DoCheckAdmission: voq manager not set");
    NS_ASSERT_MSG(tm, "OccamyAdmissionControl::DoCheckAdmission: traffic manager not set");

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = tm->MapVOQId(port, tc);
    double dtDropAlpha = tm->GetPriorityDTDropAlpha(tc);

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();
    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;

    uint64_t maxQueueSize = voqManager->GetMaxQueueSize(voqId);
    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > maxQueueSize)
    {
        return {AdmissionCheckResult::DROP, DropClass::AQM};
    }

    if ((onChipBuffer->GetNFreeOnChipBuffer() >= sramBufferRequired) &&
        (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired <
         dtDropAlpha * onChipBuffer->GetNFreeOnChipBuffer()))
    {
        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }

    return {AdmissionCheckResult::DROP, DropClass::SRAM};
}

} // namespace ns3
