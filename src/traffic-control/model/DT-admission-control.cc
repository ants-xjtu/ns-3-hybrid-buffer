#include "DT-admission-control.h"
#include "admission-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager-config.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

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

AdmissionControl::AdmissionCheckResult
DTAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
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

    TrafficManagerConfig::AdmissionPolicy adminPolicy 
        = tm->GetConfig().admissionPolicy;

    uint32_t size = item->GetSize();
    uint32_t sramBufferSize = tm->GetOnChipBufferSize();
    uint32_t dramChunckSize = tm->GetWcacheChunckSize();

    uint32_t sramBufferRequired = (size + sramBufferSize - 1) / sramBufferSize;
    uint32_t wcacheChunckRequired = (size + dramChunckSize - 1) / dramChunckSize;

    uint32_t wcacheChunckRemain = offChipBuffer->GetNFreeWcacheCunck();
    uint32_t dramBufferRemain = offChipBuffer->GetNFreeOffChipBuffer();

    uint32_t maxQueueSize = voqManager->GetMaxQueueSize(voqId);
    if (voqManager->GetNTotalBytes(voqId) + item->GetSize() > maxQueueSize) {
        // AQM drop
        return AdmissionCheckResult::DROP;
    } 
    
    // check DT
    if ((onChipBuffer->GetNFreeOnChipBuffer() >= sramBufferRequired) 
        && (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired 
        < dtDropAlpha * onChipBuffer->GetNFreeOnChipBuffer())) {
        // enqueue sram
        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return AdmissionCheckResult::ENQUEUE_SRAM;
    } 
    
    // try spills over into dram
    if (adminPolicy == TrafficManagerConfig::AdmissionPolicy::HYBRID) {
        // enqueue dram
        if ((wcacheChunckRemain >= wcacheChunckRequired) && (dramBufferRemain >= 1)) {
            // push to write buffer
            item->GetPacket()->SetWcacheChunckOccupy(wcacheChunckRequired);
            return AdmissionCheckResult::ENQUEUE_DRAM;
        }
    }

    // fallback: drop
    return AdmissionCheckResult::DROP;
}

} // namespace ns3