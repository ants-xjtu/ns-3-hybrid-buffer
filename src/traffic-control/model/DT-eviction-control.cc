#include "DT-eviction-control.h"

#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "proactive-eviction-threshold.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"
#include "virtual-output-queue.h"

#include "ns3/uinteger.h"

#include <algorithm>
#include <cmath>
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
            .AddConstructor<DTEvictionControl>()
            .AddAttribute("WeightUpdateTh",
                          "Weight Update Threshold",
                          UintegerValue(DTEvictionControl::DEFAULT_UPDATE_TH),
                          MakeUintegerAccessor(&DTEvictionControl::m_weightUpdateThreshold),
                          MakeUintegerChecker<uint64_t>());
    ;
    return tid;
}

DTEvictionControl::DTEvictionControl()
    : m_weightUpdateThreshold(DEFAULT_UPDATE_TH)
{
    NS_LOG_FUNCTION(this);
}

DTEvictionControl::~DTEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
DTEvictionControl::SetUpdateThreshold(uint64_t th)
{
    NS_LOG_FUNCTION(this);
    m_weightUpdateThreshold = th;
}

uint64_t
DTEvictionControl::GetUpdateThreshold() const
{
    NS_LOG_FUNCTION(this);
    return m_weightUpdateThreshold;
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

    const TrafficManagerConfig& config = tm->GetConfig();
    if (config.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::DT &&
        config.wcachePolicy == TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE)
    {
        return DoCheckBandwidthAwareEviction();
    }

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();

    uint32_t dramBufferSize = offChipBuffer->GetOffChipBufferSize();
    uint32_t dramChunckSize = offChipBuffer->GetWcacheChunckSize();

    uint32_t minDramChunckNum = dramBufferSize / dramChunckSize;

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++)
    {
        VirtualOutputQueue::State state = voqManager->GetState(id);
        uint64_t sramBufferOccupy = voqManager->GetNSramBufferOccupy(id);
        uint64_t totalByte = voqManager->GetNTotalBytes(id);
        uint32_t tc = tm->MapVOQTC(id);
        double congestionAlpha = tm->GetPriorityDTEvictAlpha(tc);

        if (config.enablePerVoqBandwidthWeight)
        {
            if (totalByte == 0)
            {
                voqManager->SetLastRank(id, 0);
            }

            uint64_t arrivalBytes = voqManager->GetNPeriodArrivalBytes(id);
            uint64_t dequeueBytes = voqManager->GetNPeriodDequeudBytes(id);
            if (arrivalBytes + dequeueBytes >= m_weightUpdateThreshold)
            {
                voqManager->SetStep(id, ComputeWeight(arrivalBytes, dequeueBytes));
                voqManager->ClearNPeriodArrivalBytes(id);
                voqManager->ClearNPeriodDequeuedBytes(id);
            }
        }

        bool sramOnly = voqManager->GetSramOnlyFlag(id);
        uint64_t evictLowTh = voqManager->GetEvictLowTh(id);

        if (!sramOnly)
        {
            if (state == VirtualOutputQueue::State::STABLE)
            {
                bool congested = false;
                bool aboveLowThreshold = totalByte > evictLowTh;
                if (config.dramTriggerMode == TrafficManagerConfig::DramTriggerMode::PROACTIVE)
                {
                    uint32_t encodedWeight = voqManager->GetStep(id);
                    double proactiveAlpha = CalculateProactiveDTEvictAlpha(encodedWeight);
                    congested =
                        (sramBufferOccupy > proactiveAlpha * sramBufferRemain) && aboveLowThreshold;
                }
                else
                {
                    congested = (sramBufferOccupy > congestionAlpha * sramBufferRemain) &&
                                aboveLowThreshold;
                }
                if (congested)
                {
                    voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
                }
            }
            else if (state == VirtualOutputQueue::State::CONGEST)
            {
                if (totalByte <= evictLowTh)
                {
                    voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
                }
            }
        }
    }

    // DRAM_DIRECT only redirects new arrivals; it must not push SRAM packets out.
    if (config.bufferModel != TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM)
    {
        return false;
    }

    // do evict
    if (dramBufferRemain >= 1 && wcacheChunckRemain >= minDramChunckNum)
    {
        // std::cout << "need evict" << std::endl;
        return true;
    }

    // dram have no space
    return false;
}

bool
DTEvictionControl::DoCheckBandwidthAwareEviction()
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    NS_ASSERT_MSG(voqManager,
                  "DTEvictionControl::DoCheckBandwidthAwareEviction: VOQ manager not set");
    NS_ASSERT_MSG(onChipBuffer,
                  "DTEvictionControl::DoCheckBandwidthAwareEviction: on-chip buffer not set");
    NS_ASSERT_MSG(tm, "DTEvictionControl::DoCheckBandwidthAwareEviction: traffic manager not set");

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    const TrafficManagerConfig& config = tm->GetConfig();
    bool shouldPushout = false;

    for (uint32_t id = 0; id < voqManager->GetNVOQ(); id++)
    {
        uint64_t totalBytes = voqManager->GetNTotalBytes(id);
        if (totalBytes == 0)
        {
            voqManager->SetLastRank(id, 0);
        }

        uint64_t arrivalBytes = voqManager->GetNPeriodArrivalBytes(id);
        uint64_t dequeueBytes = voqManager->GetNPeriodDequeudBytes(id);
        if (config.enablePerVoqBandwidthWeight &&
            arrivalBytes + dequeueBytes >= m_weightUpdateThreshold)
        {
            uint32_t step = ComputeWeight(arrivalBytes, dequeueBytes);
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
                    (sramBufferOccupy > congestionAlpha * sramBufferRemain) && aboveLowThreshold;
            }
            else
            {
                uint32_t encodedWeight = voqManager->GetStep(id);
                double proactiveAlpha = CalculateProactiveDTEvictAlpha(encodedWeight);
                congested =
                    (sramBufferOccupy > proactiveAlpha * sramBufferRemain) && aboveLowThreshold;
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
                      "DTEvictionControl::DoCheckBandwidthAwareEviction: off-chip buffer not set");
        uint32_t maxChunkNum =
            offChipBuffer->GetOffChipBufferSize() / offChipBuffer->GetWcacheChunckSize();
        return offChipBuffer->GetNFreeOffChipBuffer() >= 1 &&
               offChipBuffer->GetNFreeWcacheCunck() >= maxChunkNum;
    }

    return false;
}

uint32_t
DTEvictionControl::ComputeWeight(uint64_t arrivalBytes, uint64_t dequeueBytes)
{
    NS_LOG_FUNCTION(this);

    uint64_t diff = 0;
    if (arrivalBytes >= dequeueBytes)
    {
        diff = arrivalBytes - dequeueBytes;
    }
    diff = std::max(diff, static_cast<uint64_t>(1));

    uint64_t th = GetUpdateThreshold();
    NS_ASSERT_MSG(diff <= (arrivalBytes + dequeueBytes),
                  "DTEvictionControl::ComputeWeight: diff error");
    diff = std::min(diff, th);

    constexpr uint32_t maxStep = 255;
    constexpr uint32_t minStep = 1;
    constexpr uint32_t factor = 4;
    uint32_t step = std::floor(static_cast<double>(th << factor) / diff);
    step = std::max(step, minStep);
    step = std::min(step, maxStep);

    NS_ASSERT_MSG(step >= minStep && step <= maxStep,
                  "DTEvictionControl::ComputeWeight: step not set");
    return step;
}

} // namespace ns3
