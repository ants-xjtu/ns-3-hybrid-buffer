#include "bandwidth-aware-admission-control.h"
#include "admission-control.h"
#include "on-chip-buffer.h"
#include "traffic-manager-config.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("BandwidthAwareAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(BandwidthAwareAdmissionControl);

TypeId
BandwidthAwareAdmissionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::BandwidthAwareAdmissionControl")
            .SetParent<AdmissionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<BandwidthAwareAdmissionControl>()
    ;
    return tid;
}

BandwidthAwareAdmissionControl::BandwidthAwareAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

BandwidthAwareAdmissionControl::~BandwidthAwareAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

AdmissionControl::AdmissionDecision
BandwidthAwareAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<TrafficManager> tm = GetObject<TrafficManager>();

    uint32_t port = item->GetPacket()->GetTmDstPort();
    uint32_t tc = item->GetPacket()->GetTmTrafficClass();
    uint32_t voqId = tm->MapVOQId(port, tc);
    double dtDropAlpha = tm->GetPriorityDTDropAlpha(tc);
    bool sramOnly = voqManager->GetSramOnlyFlag(voqId);

    TrafficManagerConfig::AdmissionPolicy adminPolicy 
        = tm->GetConfig().admissionPolicy;

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();
    uint32_t dramChunckSize = tm->GetWcacheChunckSize();
    uint32_t dramBufferSize = tm->GetOffChipBufferSize();

    uint32_t maxDramChunckNum = dramBufferSize / dramChunckSize;

    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;
    uint32_t wcacheChunckRequired = (size + dramChunckSize - 1) / dramChunckSize;

    uint32_t sramBufferRemain = onChipBuffer->GetNFreeOnChipBuffer();
    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();
    uint32_t wcacheChunckAlloc = offChipBuffer->GetNAllocatedWcacheChunck();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();

    uint64_t lastRank = voqManager->GetLastRank(voqId);
    uint32_t step = voqManager->GetStep(voqId);
    Ptr<DramBundle> bundle = voqManager->GetDramBundle(voqId);
    uint64_t virtualTime = offChipBuffer->GetVirtualTime();

    uint64_t maxQueueSize = voqManager->GetMaxQueueSize(voqId);
    bool bandwidthAware = tm->GetConfig().bbmWcachePolicy ==
                          TrafficManagerConfig::BbmWcachePolicy::BANDWIDTH_AWARE;

    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > maxQueueSize) {
        // AQM drop
        return {AdmissionCheckResult::DROP, DropClass::AQM};
    }

    auto tryEnqueueSram = [&]() -> bool {
        if (sramBufferRemain < sramBufferRequired) {
            return false;
        }

        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return true;
    };

    if (adminPolicy == TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY || sramOnly) {
        if ((sramBufferRemain >= sramBufferRequired) &&
            (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired <
             dtDropAlpha * sramBufferRemain)) {
            item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
            return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
        }

        return {AdmissionCheckResult::DROP, DropClass::SRAM};
    }

    if (voqManager->GetState(voqId) == VirtualOutputQueue::State::STABLE) {
        if (!tryEnqueueSram()) {
            return {AdmissionCheckResult::DROP, DropClass::SRAM};
        }

        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }
    
    // try spills over into dram
    DropClass dropClass = DropClass::DRAM;
    if (adminPolicy == TrafficManagerConfig::AdmissionPolicy::HYBRID && dramBufferRemain >= 1) {
        // enqueue dram
        uint32_t newRank;

        if ((bundle == nullptr) 
            || (wcacheChunckRequired + bundle->GetWcacheChunckOccupy() > maxDramChunckNum)) {
            // alloc new bundle
            newRank = std::max(lastRank, virtualTime);
            // std::cout << "step: " << step << std::endl;

            if (wcacheChunckRemain >= wcacheChunckRequired) {
                if (!bandwidthAware) {
                    item->GetPacket()->SetRank(0);
                    item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
                    return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
                }

                if (wcacheChunckRemain > wcacheChunckAlloc) {
                    // wcache usage < 50%, push directly
                    // std::cout << "wcache < 50 %" << std::endl;
                    item->GetPacket()->SetRank(newRank);
                    voqManager->SetLastRank(voqId, newRank + step);
                    item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
                    return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
                } else {
                    uint32_t medianRank = offChipBuffer->GetMedianRank();
                    // std::cout << "median: " << medianRank << ", new: " << newRank << std::endl;
                    if (newRank <= medianRank) {
                        // std::cout << "wcache >= 50 %" << std::endl;
                        item->GetPacket()->SetRank(newRank);
                        voqManager->SetLastRank(voqId, newRank + step);
                        item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
                        return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
                    }
                }
            } 

            // if possible, move back to sram
            dropClass = DropClass::SRAM;
            if ((onChipBuffer->GetNFreeOnChipBuffer() >= sramBufferRequired) 
                && (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired 
                < dtDropAlpha * sramBufferRemain)) {
                // enqueue sram
                // std::cout << "move back to sram when alloc new bundle" << std::endl;
                item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
                return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
            } 
        } else {
            newRank = bundle->GetRank();

            if (wcacheChunckRemain >= wcacheChunckRequired) {
                if (!bandwidthAware) {
                    item->GetPacket()->SetRank(0);
                } else {
                    item->GetPacket()->SetRank(newRank);
                }
                item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
                return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
            } else {
                // if possible, move back to sram
                dropClass = DropClass::SRAM;
                if ((onChipBuffer->GetNFreeOnChipBuffer() >= sramBufferRequired) 
                    && (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired 
                    < dtDropAlpha * sramBufferRemain)) {
                    // enqueue sram
                    // std::cout << "move back to sram when reuse current bundle" << std::endl;
                    item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
                    return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
                } 
            }
        }

        // newRank = std::max(lastRank, virtualTime);
        // // std::cout << "step: " << step << std::endl;

        // if (wcacheChunckRemain >= wcacheChunckRequired) {
        //     if (wcacheChunckRemain > wcacheChunckAlloc) {
        //         // wcache usage < 50%, push directly
        //         // std::cout << "wcache < 50 %" << std::endl;
        //         item->GetPacket()->SetRank(newRank);
        //         voqManager->SetLastRank(voqId, newRank + step);
        //         item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
        //         return AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM;
        //     } else {
        //         uint32_t medianRank = offChipBuffer->GetMedianRank();
        //             // std::cout << "median: " << medianRank << ", new: " << newRank << std::endl;
        //         if (newRank <= medianRank) {
        //                 // std::cout << "wcache >= 50 %" << std::endl;
        //                 item->GetPacket()->SetRank(newRank);
        //                 voqManager->SetLastRank(voqId, newRank + step);
        //                 item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
        //                 return AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM;
        //         }
        //     }
        // } 

        // // if possible, move back to sram
        // if ((onChipBuffer->GetNFreeOnChipBuffer() >= sramBufferRequired) 
        //     && (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired 
        //     < dtDropAlpha * sramBufferRemain)) {
        //     // enqueue sram
        //     // std::cout << "move back to sram when alloc new bundle" << std::endl;
        //     item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        //     return AdmissionCheckResult::ENQUEUE_SRAM;
        // } 
    }

    // fallback: drop
    return {AdmissionCheckResult::DROP, dropClass};
}

} // namespace ns3
