#include "themis-admission-control.h"

#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/log.h"

#include <algorithm>
#include <cstdint>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("ThemisAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(ThemisAdmissionControl);

TypeId
ThemisAdmissionControl::GetTypeId()
{
    static TypeId tid = TypeId("ns3::ThemisAdmissionControl")
                            .SetParent<AdmissionControl>()
                            .SetGroupName("TrafficControl")
                            .AddConstructor<ThemisAdmissionControl>();
    return tid;
}

ThemisAdmissionControl::ThemisAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

ThemisAdmissionControl::~ThemisAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

AdmissionControl::AdmissionDecision
ThemisAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(onChipBuffer, "ThemisAdmissionControl::DoCheckAdmission: on-chip buffer not set");
    NS_ASSERT_MSG(offChipBuffer,
                  "ThemisAdmissionControl::DoCheckAdmission: off-chip buffer not set");
    NS_ASSERT_MSG(voqManager, "ThemisAdmissionControl::DoCheckAdmission: voq manager not set");
    NS_ASSERT_MSG(tm, "ThemisAdmissionControl::DoCheckAdmission: traffic manager not set");

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = tm->MapVOQId(port, tc);

    uint64_t seq = voqManager->GetLastRank(voqId) + 1;
    voqManager->SetLastRank(voqId, seq);
    uint64_t rank = (static_cast<uint64_t>(tc) << 56) | seq;
    item->GetPacket()->SetRank(rank);

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();
    uint32_t wcacheChunkSize = tm->GetWcacheChunckSize();

    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;
    uint32_t wcacheChunkRequired = (size + wcacheChunkSize - 1) / wcacheChunkSize;

    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > voqManager->GetMaxQueueSize(voqId))
    {
        return {AdmissionCheckResult::DROP, DropClass::AQM};
    }

    bool sramOnly = voqManager->GetSramOnlyFlag(voqId);
    if (sramOnly)
    {
        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }

    uint64_t minRank = tm->GetThemisHbmMinRank(port);
    if (rank < minRank)
    {
        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }

    uint32_t freeWcache = offChipBuffer->GetNFreeWcacheCunck();
    uint32_t freeDramBundle = offChipBuffer->GetNFreeOffChipBuffer();
    uint32_t maxChunkNum = offChipBuffer->GetOffChipBufferSize() / wcacheChunkSize;
    Ptr<DramBundle> openBundle = tm->GetThemisOpenDramBundle(port);
    // Keep admission aligned with PacketAdmissionChecked()'s Themis DRAM enqueue path.
    bool needNewBundle = (openBundle == nullptr) ||
                         (wcacheChunkRequired + openBundle->GetWcacheChunckOccupy() > maxChunkNum);

    if (freeWcache < wcacheChunkRequired)
    {
        return {AdmissionCheckResult::DROP, DropClass::DRAM};
    }

    if (needNewBundle && freeDramBundle < 1)
    {
        return {AdmissionCheckResult::DROP, DropClass::DRAM};
    }

    item->GetPacket()->SetWcacheChunckOccupy(wcacheChunkRequired);
    return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
}

} // namespace ns3
