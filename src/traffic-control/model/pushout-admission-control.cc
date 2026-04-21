#include "pushout-admission-control.h"

#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/log.h"

#include <cstdint>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("PushoutAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(PushoutAdmissionControl);

TypeId
PushoutAdmissionControl::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::PushoutAdmissionControl")
            .SetParent<AdmissionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<PushoutAdmissionControl>();
    return tid;
}

PushoutAdmissionControl::PushoutAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

PushoutAdmissionControl::~PushoutAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

AdmissionControl::AdmissionDecision
PushoutAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(onChipBuffer,
                  "PushoutAdmissionControl::DoCheckAdmission: on-chip buffer not set");
    NS_ASSERT_MSG(voqManager,
                  "PushoutAdmissionControl::DoCheckAdmission: voq manager not set");
    NS_ASSERT_MSG(tm, "PushoutAdmissionControl::DoCheckAdmission: traffic manager not set");

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = tm->MapVOQId(port, tc);

    uint64_t maxQueueSize = voqManager->GetMaxQueueSize(voqId);
    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > maxQueueSize)
    {
        return {AdmissionCheckResult::DROP, DropClass::AQM};
    }

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();
    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;

    if (onChipBuffer->GetNFreeOnChipBuffer() < sramBufferRequired)
    {
        return {AdmissionCheckResult::DROP, DropClass::SRAM};
    }

    item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
    return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
}

} // namespace ns3
