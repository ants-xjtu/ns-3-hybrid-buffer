#include "DT-admission-control.h"
#include "admission-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager-config.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("DTAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(DTAdmissionControl);

TypeId
DTAdmissionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::DTAdmissionControl")
            .SetParent<AdmissionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<DTAdmissionControl>()
    ;
    return tid;
}

DTAdmissionControl::DTAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

DTAdmissionControl::~DTAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

AdmissionControl::AdmissionDecision
DTAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(onChipBuffer, "DTAdmissionControl::DoCheckAdmission: on-chip buffer not set");
    NS_ASSERT_MSG(voqManager, "DTAdmissionControl::DoCheckAdmission: voq manager not set");
    NS_ASSERT_MSG(tm, "DTAdmissionControl::DoCheckAdmission: traffic manager not set");
    if (tm->GetConfig().UsesOffChipBuffer()) {
        NS_ASSERT_MSG(offChipBuffer,
                      "DTAdmissionControl::DoCheckAdmission: off-chip buffer not set");
    }

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = tm->MapVOQId(port, tc);
    double dtDropAlpha = tm->GetPriorityDTDropAlpha(tc);
    bool sramOnly = voqManager->GetSramOnlyFlag(voqId);

    TrafficManagerConfig::AdmissionPolicy adminPolicy 
        = tm->GetConfig().admissionPolicy;

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();

    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;
    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();

    uint64_t maxQueueSize = voqManager->GetMaxQueueSize(voqId);
    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > maxQueueSize) {
        // AQM drop
        return {AdmissionCheckResult::DROP, DropClass::AQM};
    }

    auto tryEnqueueSram = [&]() -> bool {
        if ((sramBufferRemain < sramBufferRequired) ||
            (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired >=
             dtDropAlpha * sramBufferRemain))
        {
            return false;
        }

        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return true;
    };

    if (adminPolicy == TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY || sramOnly)
    {
        if (tryEnqueueSram())
        {
            return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
        }

        return {AdmissionCheckResult::DROP, DropClass::SRAM};
    }

    NS_ASSERT_MSG(offChipBuffer, "DTAdmissionControl::DoCheckAdmission: off-chip buffer not set");

    uint32_t dramChunckSize = tm->GetWcacheChunckSize();
    uint32_t dramBufferSize = tm->GetOffChipBufferSize();
    uint32_t maxDramChunckNum = dramBufferSize / dramChunckSize;
    uint32_t wcacheChunckRequired = (size + dramChunckSize - 1) / dramChunckSize;
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();
    Ptr<DramBundle> bundle = voqManager->GetDramBundle(voqId);
    bool needsNewBundle =
        bundle == nullptr ||
        wcacheChunckRequired + bundle->GetWcacheChunckOccupy() > maxDramChunckNum;

    auto tryEnqueueDram = [&]() -> bool {
        if (wcacheChunckRemain < wcacheChunckRequired) {
            return false;
        }

        item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
        return true;
    };

    if (voqManager->GetState(voqId) == VirtualOutputQueue::State::STABLE) {
        if (!tryEnqueueSram()) {
            return {AdmissionCheckResult::DROP, DropClass::SRAM};
        }

        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }

    if (needsNewBundle && dramBufferRemain < 1)
    {
        return {AdmissionCheckResult::DROP, DropClass::DRAM};
    }

    if (tryEnqueueDram())
    {
        return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
    }

    if (tryEnqueueSram())
    {
        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }

    return {AdmissionCheckResult::DROP, DropClass::SRAM};
}

} // namespace ns3
