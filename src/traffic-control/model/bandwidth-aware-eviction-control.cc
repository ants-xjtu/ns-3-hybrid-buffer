#include "bandwidth-aware-eviction-control.h"

#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "proactive-eviction-threshold.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/uinteger.h"

#include <cmath>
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
                MakeUintegerChecker<uint64_t>());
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

    NS_ASSERT_MSG(voqManager,
                  "BandwidthAwareEvictionControl::DoCheckEviction: VOQ manager not set");
    NS_ASSERT_MSG(onChipBuffer,
                  "BandwidthAwareEvictionControl::DoCheckEviction: on-chip buffer not set");
    NS_ASSERT_MSG(tm, "BandwidthAwareEvictionControl::DoCheckEviction: traffic manager not set");

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    const TrafficManagerConfig& config = tm->GetConfig();
    bool shouldPushout = false;

    // update weight
    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++)
    {
        uint64_t totalBytes = voqManager->GetNTotalBytes(id);
        if (totalBytes == 0)
        {
            // reset rank
            // std::cout << "reset rank: " << id << std::endl;
            voqManager->SetLastRank(id, 0);
        }

        uint64_t arrivalBytes = voqManager->GetNPeriodArrivalBytes(id);
        uint64_t dequeueBytes = voqManager->GetNPeriodDequeudBytes(id);
        if (config.enablePerVoqBandwidthWeight &&
            arrivalBytes + dequeueBytes >= m_weightUpdateThreshold)
        {
            // update weight
            uint32_t step = ComputeWeight(id, arrivalBytes, dequeueBytes);
            // update statistics
            voqManager->SetStep(id, step);
            voqManager->ClearNPeriodArrivalBytes(id);
            voqManager->ClearNPeriodDequeuedBytes(id);
        }

        if (voqManager->GetSramOnlyFlag(id))
        {
            continue;
        }

        uint32_t tc = tm->MapVOQTC(id);
        double congestionAlpha = tm->GetPriorityDTEvictAlpha(tc);
        // double congestionAlpha = 1.0;

        uint64_t sramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
        uint64_t evictLowTh = voqManager->GetEvictLowTh(id);

        VirtualOutputQueue::State state = voqManager->GetState(id);

        if (state == VirtualOutputQueue::State::STABLE)
        {
            bool congested = false;
            bool aboveLowThreshold = totalBytes > evictLowTh;
            if (config.dramTriggerMode == TrafficManagerConfig::DramTriggerMode::REACTIVE)
            {
                congested =
                    sramBufferOccupy > congestionAlpha * sramBufferRemain && aboveLowThreshold;
            }
            else
            {
                uint32_t step = voqManager->GetStep(id);
                double proactiveAlpha = CalculateProactiveDTEvictAlpha(step);
                congested =
                    sramBufferOccupy > proactiveAlpha * sramBufferRemain && aboveLowThreshold;
            }
            if (congested)
            {
                voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
            }
        }
        else if (state == VirtualOutputQueue::State::CONGEST)
        {
            if (totalBytes <= evictLowTh)
            {
                voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
            }
        }

        if (config.bufferModel == TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM &&
            voqManager->GetState(id) == VirtualOutputQueue::State::CONGEST)
        {
            shouldPushout = true;
        }
    }

    if (shouldPushout)
    {
        Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
        NS_ASSERT_MSG(offChipBuffer,
                      "BandwidthAwareEvictionControl::DoCheckEviction: off-chip buffer not set");
        uint32_t maxChunkNum =
            offChipBuffer->GetOffChipBufferSize() / offChipBuffer->GetWcacheChunckSize();
        return offChipBuffer->GetNFreeOffChipBuffer() >= 1 &&
               offChipBuffer->GetNFreeWcacheCunck() >= maxChunkNum;
    }

    return false;
}

uint32_t
BandwidthAwareEvictionControl::ComputeWeight(uint32_t id,
                                             uint64_t arrivalBytes,
                                             uint64_t dequeueBytes)
{
    NS_LOG_FUNCTION(this);

    uint64_t diff = 0;
    // ignore negative
    if (arrivalBytes >= dequeueBytes)
    {
        diff = arrivalBytes - dequeueBytes;
    }
    diff = std::max(diff, (uint64_t)1);

    uint64_t th = GetUpdateThreshold();
    // std::cout << "diff: " << diff << ", th: " << th << std::endl;
    NS_ASSERT_MSG(diff <= (arrivalBytes + dequeueBytes),
                  "TrafficAwareEvictionControl::UpdateWeight: diff error");
    diff = std::min(diff, th); // shaping

    // weight map
    uint32_t step = 0;
    uint32_t maxStep = 255;
    uint32_t minStep = 1;
    uint32_t factor = 4; // scale to 16

    // std::cout << diff << ", " << th << std::endl;
    step = std::floor(static_cast<double>(th << factor) / diff);
    step = std::max(step, minStep);
    step = std::min(step, maxStep);

    NS_ASSERT_MSG(step >= minStep && step <= maxStep,
                  "TrafficAwareEvictionControl::UpdateWeight: step not set");

    return step;
}

} // namespace ns3
