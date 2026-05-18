#include "pushout-eviction-control.h"

#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/log.h"
#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("PushoutEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(PushoutEvictionControl);

TypeId
PushoutEvictionControl::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::PushoutEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<PushoutEvictionControl>()
            .AddAttribute("LowFreeSramBuffers",
                          "Start pushout once free SRAM buffers fall to or below this watermark.",
                          UintegerValue(PushoutEvictionControl::DEFAULT_LOW_FREE_SRAM_BUFFERS),
                          MakeUintegerAccessor(&PushoutEvictionControl::m_lowFreeSramBuffers),
                          MakeUintegerChecker<uint32_t>());
    return tid;
}

PushoutEvictionControl::PushoutEvictionControl()
    : m_lowFreeSramBuffers(DEFAULT_LOW_FREE_SRAM_BUFFERS)
{
    NS_LOG_FUNCTION(this);
}

PushoutEvictionControl::~PushoutEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

bool
PushoutEvictionControl::DoCheckEviction()
{
    NS_LOG_FUNCTION(this);

    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(offChipBuffer,
                  "PushoutEvictionControl::DoCheckEviction: off-chip buffer not set");
    NS_ASSERT_MSG(onChipBuffer,
                  "PushoutEvictionControl::DoCheckEviction: on-chip buffer not set");
    NS_ASSERT_MSG(voqManager,
                  "PushoutEvictionControl::DoCheckEviction: voq manager not set");
    NS_ASSERT_MSG(tm, "PushoutEvictionControl::DoCheckEviction: traffic manager not set");

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); ++id)
    {
        if (!voqManager->GetSramOnlyFlag(id))
        {
            voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
        }
    }

    uint32_t freeSramBuffers = onChipBuffer->GetNFreeOnChipBuffer();
    if (freeSramBuffers > m_lowFreeSramBuffers)
    {
        return false;
    }

    bool foundVictim = false;
    uint32_t victimId = 0;
    uint32_t victimTc = 0;
    uint64_t victimSramOccupy = 0;

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); ++id)
    {
        if (voqManager->GetSramOnlyFlag(id))
        {
            continue;
        }

        Ptr<VirtualOutputQueue> voq = voqManager->GetInternalQueue(id);
        NS_ASSERT_MSG(voq, "PushoutEvictionControl::DoCheckEviction: can not get voq");

        Ptr<VirtualOutputQueue::InternalQueue> queue = voq->GetPrimaryQueue();
        if (!queue || queue->IsEmpty())
        {
            continue;
        }

        uint64_t sramOccupy = voqManager->GetNSramBufferOccupy(id);
        if (sramOccupy == 0)
        {
            continue;
        }

        uint32_t tc = tm->MapVOQTC(id);
        bool better = !foundVictim || tc > victimTc ||
                      (tc == victimTc &&
                       (sramOccupy > victimSramOccupy ||
                        (sramOccupy == victimSramOccupy && id < victimId)));
        if (!better)
        {
            continue;
        }

        foundVictim = true;
        victimId = id;
        victimTc = tc;
        victimSramOccupy = sramOccupy;
    }

    if (!foundVictim)
    {
        return false;
    }

    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();
    uint32_t maxChunckNum =
        offChipBuffer->GetOffChipBufferSize() / offChipBuffer->GetWcacheChunckSize();
    if (dramBufferRemain < 1 || wcacheChunckRemain < maxChunckNum)
    {
        return false;
    }

    voqManager->SetState(victimId, VirtualOutputQueue::State::CONGEST);
    return true;
}

} // namespace ns3
