#include "occamy-eviction-control.h"
#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"
#include "virtual-output-queue.h"

#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("OccamyEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(OccamyEvictionControl);

TypeId
OccamyEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::OccamyEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<OccamyEvictionControl>()
    ;
    return tid;
}

OccamyEvictionControl::OccamyEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

OccamyEvictionControl::~OccamyEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
OccamyEvictionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
}

bool
OccamyEvictionControl::DoCheckEviction()
{
    NS_LOG_FUNCTION(this);

    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();

    uint32_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();
    uint32_t dramChunckSize = offChipBuffer->GetWcacheChunckSize();

    uint32_t minDramChunckNum = dramBufferSize / dramChunckSize;

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++) {
        uint64_t sramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
        uint32_t tc = tm->MapVOQTC(id);
        uint32_t dtEvictAlpha = tm->GetPriorityDTEvictAlpha(tc);
        bool sramOnly = voqManager->GetSramOnlyFlag(id);

        if (!sramOnly) {
            if (sramBufferOccupy > dtEvictAlpha * sramBufferRemain) {
                voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
            } else {
                voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
            }
        }
    }

    // do evict
    if (dramBufferRemain >= 1 
        && wcacheChunckRemain >= minDramChunckNum) {
        return true;
    }

    // dram have no space
    return false;
}

} // namespace ns3