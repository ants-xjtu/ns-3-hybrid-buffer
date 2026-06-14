#include "bandwidth-aware-eviction-control.h"
#include "eviction-control.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("BandwidthAwareEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(BandwidthAwareEvictionControl);

TypeId
BandwidthAwareEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::BandwidthAwareEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<BandwidthAwareEvictionControl>()
            .AddAttribute(
                "WeightUpdateTh",
                "Weight Update Threshold",
                UintegerValue(BandwidthAwareEvictionControl::DEFAULT_UPDATE_TH),
                MakeUintegerAccessor(&BandwidthAwareEvictionControl::m_weightUpdateThreshold),
                MakeUintegerChecker<uint64_t>())  
    ;
    return tid;
}

BandwidthAwareEvictionControl::BandwidthAwareEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

BandwidthAwareEvictionControl::~BandwidthAwareEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
BandwidthAwareEvictionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
}

void
BandwidthAwareEvictionControl::SetUpdateThreshold(uint64_t th)
{
    NS_LOG_FUNCTION(this);
    m_weightUpdateThreshold = th;
}

uint64_t
BandwidthAwareEvictionControl::GetUpdateThreshold() const
{
    NS_LOG_FUNCTION(this);
    return m_weightUpdateThreshold;
}

bool
BandwidthAwareEvictionControl::DoCheckEviction()
{
    NS_LOG_FUNCTION(this);
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();

    // update weight
    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++) {
        uint64_t totalBytes = voqManager->GetNTotalBytes(id);
        if (totalBytes == 0) {
            // reset rank
            // std::cout << "reset rank: " << id << std::endl;
            voqManager->SetLastRank(id, 0);
        }

        uint64_t arrivalBytes = voqManager->GetNPeriodArrivalBytes(id);
        uint64_t dequeueBytes = voqManager->GetNPeriodDequeudBytes(id);
        if (arrivalBytes + dequeueBytes >= m_weightUpdateThreshold) {
            // update weight
            uint32_t step = ComputeWeight(id, arrivalBytes, dequeueBytes);
            // update statistics
            voqManager->SetStep(id, step);
            voqManager->ClearNPeriodArrivalBytes(id);
            voqManager->ClearNPeriodDequeuedBytes(id);
        }

        if (voqManager->GetSramOnlyFlag(id)) {
            continue;
        }

        uint32_t tc = tm->MapVOQTC(id);
        uint64_t sramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
        uint64_t evictLowTh = voqManager->GetEvictLowTh(id);
        uint64_t evictHighTh = 1 << 20; // 1M bytes, for test, can be configured
        double congestionAlpha = tm->GetPriorityDTEvictAlpha(tc);
        VirtualOutputQueue::State state = voqManager->GetState(id);

        if (state == VirtualOutputQueue::State::STABLE) {
            // dt th
            // if (sramBufferOccupy > congestionAlpha * sramBufferRemain) {
            //     voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
            // }
            // low evict th
            // if (totalBytes >= evictLowTh) {
            //     voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
            // }
            // high evict th
            if (totalBytes >= evictHighTh) {
                voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
            }
        } else if (state == VirtualOutputQueue::State::CONGEST) {
            if (totalBytes < evictLowTh) {
                voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
            }
        }
    }
    
    // do not need evict 
    return false;
}

uint32_t
BandwidthAwareEvictionControl::ComputeWeight(uint32_t id, uint64_t arrivalBytes, uint64_t dequeueBytes)
{
    NS_LOG_FUNCTION(this);
    
    uint64_t diff = 0;
    // ignore negative
    if (arrivalBytes >= dequeueBytes) {
        diff = arrivalBytes - dequeueBytes;
    }
    diff = std::max(diff, (uint64_t)1);
    
    uint64_t th = GetUpdateThreshold();
    // std::cout << "diff: " << diff << ", th: " << th << std::endl;
    NS_ASSERT_MSG(diff <= (arrivalBytes + dequeueBytes), "TrafficAwareEvictionControl::UpdateWeight: diff error");
    diff = std::min(diff, th); // shaping

    // weight map
    uint32_t step = 0;
    uint32_t maxStep = 256;
    uint32_t minStep = 1;
    uint32_t factor = 4; // scale to 16
    
    // std::cout << diff << ", " << th << std::endl;
    step = std::round((double)(th << factor) / diff);
    step = std::max(step, minStep);
    step = std::min(step, maxStep);

    NS_ASSERT_MSG(step >= minStep && step <= maxStep, "TrafficAwareEvictionControl::UpdateWeight: step not set");

    return step;
}

} // namespace ns3
