#include "DT-eviction-control.h"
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
NS_LOG_COMPONENT_DEFINE("DTEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(DTEvictionControl);

TypeId
DTEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::DTEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<DTEvictionControl>();
    ;
    return tid;
}

DTEvictionControl::DTEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

DTEvictionControl::~DTEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

bool
DTEvictionControl::DoCheckEviction()
{
    NS_LOG_FUNCTION(this);

    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(offChipBuffer, "DTEvictionControl::DoCheckEviction: off-chip buffer not set");
    NS_ASSERT_MSG(onChipBuffer, "DTEvictionControl::DoCheckEviction: on-chip buffer not set");
    NS_ASSERT_MSG(voqManager, "DTEvictionControl::DoCheckEviction: voq manager not set");
    NS_ASSERT_MSG(tm, "DTEvictionControl::DoCheckEviction: traffic manager not set");

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();

    uint32_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();
    uint32_t dramChunckSize = offChipBuffer->GetWcacheChunckSize();

    uint32_t minDramChunckNum = dramBufferSize / dramChunckSize;

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++) {
        VirtualOutputQueue::State state = voqManager->GetState(id);
        uint64_t sramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
        uint64_t totalByte = voqManager->GetNTotalBytes(id);
        uint32_t tc = tm->MapVOQTC(id);
        double congestionAlpha = tm->GetPriorityDTEvictAlpha(tc);
        
        bool sramOnly = voqManager->GetSramOnlyFlag(id);
        uint32_t evictLowTh = voqManager->GetEvictLowTh(id);
        
        if (tm->GetConfig().bufferModel == TrafficManagerConfig::BufferModel::DRAM_DIRECT) {
            congestionAlpha = tm->GetPriorityDTDropAlpha(tc);
        
            if (!sramOnly) {
                if (sramBufferOccupy > congestionAlpha * sramBufferRemain) {
                    // evict this voq
                    voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
                } else {
                    voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
                }
            }
        } else {
            congestionAlpha = tm->GetPriorityDTEvictAlpha(tc);

            if (!sramOnly) {
                if (state == VirtualOutputQueue::State::STABLE) {
                    if ((sramBufferOccupy > congestionAlpha * sramBufferRemain) 
                        && (totalByte > evictLowTh)) {
                        // evict this voq
                        voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
                    }
                } else if (state == VirtualOutputQueue::State::CONGEST) {
                    if (totalByte <= evictLowTh) {
                        voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
                    }
                }
            }
        }
    }

    // do evict
    if (dramBufferRemain >= 1 
        && wcacheChunckRemain >= minDramChunckNum) {
        // std::cout << "need evict" << std::endl;
        return true;
    }

    // dram have no space
    return false;
}

} // namespace ns3
