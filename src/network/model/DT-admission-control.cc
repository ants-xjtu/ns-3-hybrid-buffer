#include "DT-admission-control.h"
#include "admission-control.h"
#include "on-chip-buffer.h"
#include "switch-mmu.h"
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
            .SetGroupName("network")
            .AddConstructor<DTAdmissionControl>()
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(8),
                MakeUintegerAccessor(&DTAdmissionControl::SetNPriority, &DTAdmissionControl::GetNPriority),
                MakeUintegerChecker<uint64_t>())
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

void
DTAdmissionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    m_alphaPerPriority.resize(m_nPriority);
    m_alphaPerPriority = {8, 4,  2, 1, 3.0 / 4, 5.0 / 8, 9.0 / 16, 17.0 / 32};

    m_wredThPerPriority.resize(m_nPriority);
    m_wredThPerPriority = {75 << 20L, 75 << 20L, 75 << 20L, 75 << 20L, 75 << 20L, 75 << 20L, 75 << 20L, 75 << 20L};
}

void
DTAdmissionControl::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this << nPriority);
    m_nPriority = nPriority;
}

uint32_t
DTAdmissionControl::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void 
DTAdmissionControl::SetPriorityAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_alphaPerPriority[prio] = alpha;
}

double
DTAdmissionControl::GetPriorityAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_alphaPerPriority[prio];
}

void 
DTAdmissionControl::SetPriorityWredTh(uint32_t prio, uint64_t th)
{
    NS_LOG_FUNCTION(this << prio << th);
    m_wredThPerPriority[prio] = th;
}

uint64_t
DTAdmissionControl::GetPriorityWredTh(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_wredThPerPriority[prio];
}

AdmissionControl::AdmissionCheckResult
DTAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    
    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t priority = item->GetPacket()->GetMmuUsedPriority();
    double alpha = GetPriorityAlpha(priority);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();

    uint64_t buffer_occupy = (item->GetSize() + onChipBuffer->GetOnChipBufferSize() - 1) / onChipBuffer->GetOnChipBufferSize();

    if (voqManager->GetNTotalBytes(port, priority) + item->GetSize() > GetPriorityWredTh(priority)) {
        // AQM drop
        return AdmissionCheckResult::DROP;
    } else if (onChipBuffer->GetNFreeOnChipBuffer() < buffer_occupy) {
        // no enough buffers
        return AdmissionCheckResult::DROP;
    } else if (voqManager->GetNSramBufferOccupy(port, priority) + buffer_occupy 
        > alpha * onChipBuffer->GetNFreeOnChipBuffer()) {
        // DT drop
        return AdmissionCheckResult::DROP;
    } 

    // enqueue sram now
    return AdmissionCheckResult::ENQUEUE_SRAM;
}

} // namespace ns3