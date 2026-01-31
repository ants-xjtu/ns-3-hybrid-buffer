#include "traffic-aware-admission-control.h"
#include "admission-control.h"
#include "on-chip-buffer.h"
#include "switch-mmu.h"
#include "virtual-output-queue-manager.h"
#include "virtual-output-queue.h"

#include "ns3/uinteger.h"

#include <cstdint>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("TrafficAwareAdmissionControl");

NS_OBJECT_ENSURE_REGISTERED(TrafficAwareAdmissionControl);

TypeId
TrafficAwareAdmissionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::TrafficAwareAdmissionControl")
            .SetParent<AdmissionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<TrafficAwareAdmissionControl>()
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(SwitchMmu::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&TrafficAwareAdmissionControl::SetNPriority, &TrafficAwareAdmissionControl::GetNPriority),
                MakeUintegerChecker<uint64_t>(1, SwitchMmu::MAX_PRIORITY_NUM))
            .AddAttribute(
                "AlphaPriomap",
                "The DT admission alpha for each priority",
                MmuFloatPriomapValue(MmuFloatPriomap{{8, 4,  2, 1, 3.0 / 4, 5.0 / 8, 9.0 / 16, 17.0 / 32}}),
                MakeMmuFloatPriomapAccessor(&TrafficAwareAdmissionControl::m_alphaPerPriority),
                MakeMmuFloatPriomapChecker())
            .AddAttribute(
                "WredPriomap",
                "The WRED threshold for each priority",
                MmuIntegerPriomapValue(MmuIntegerPriomap{{75L << 20, 75L << 20, 75L << 20, 75L << 20, 75L << 20, 75L << 20, 75L << 20, 75L << 20}}),
                MakeMmuIntegerPriomapAccessor(&TrafficAwareAdmissionControl::m_wredThPerPriority),
                MakeMmuIntegerPriomapChecker());
    ;
    return tid;
}

TrafficAwareAdmissionControl::TrafficAwareAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

TrafficAwareAdmissionControl::~TrafficAwareAdmissionControl()
{
    NS_LOG_FUNCTION(this);
}

void
TrafficAwareAdmissionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
}

void
TrafficAwareAdmissionControl::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this << nPriority);
    m_nPriority = nPriority;
}

uint32_t
TrafficAwareAdmissionControl::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void 
TrafficAwareAdmissionControl::SetPriorityAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_alphaPerPriority[prio] = alpha;
}

double
TrafficAwareAdmissionControl::GetPriorityAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_alphaPerPriority[prio];
}

void 
TrafficAwareAdmissionControl::SetPriorityWredTh(uint32_t prio, uint64_t th)
{
    NS_LOG_FUNCTION(this << prio << th);
    m_wredThPerPriority[prio] = th;
}

uint64_t
TrafficAwareAdmissionControl::GetPriorityWredTh(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_wredThPerPriority[prio];
}

AdmissionControl::AdmissionCheckResult
TrafficAwareAdmissionControl::DoCheckAdmission(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    
    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t priority = item->GetPacket()->GetMmuUsedPriority();
    double alpha = GetPriorityAlpha(priority);

    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();

    uint64_t buffer_occupy = 
        (item->GetSize() + onChipBuffer->GetOnChipBufferSize() - 1) / onChipBuffer->GetOnChipBufferSize();

    // std::cout << "buffer occupy: " << buffer_occupy << std::endl;
    // std::cout << "free buffers: " << onChipBuffer->GetNFreeOnChipBuffer() << std::endl;

    VirtualOutputQueue::State status = voqManager->GetState(port, priority);

    if (voqManager->GetNTotalBytes(port, priority) + item->GetSize() > GetPriorityWredTh(priority)) {
        // AQM drop
        // std::cout << "aqm drop" << std::endl;
        item->GetPacket()->SetLocation(Packet::Location::DROP);
        return AdmissionCheckResult::DROP;
    }

    if (status == VirtualOutputQueue::State::STABLE) {
        if (onChipBuffer->GetNFreeOnChipBuffer() < buffer_occupy) {
            // no enough buffers
            // std::cout << "buffer overflow drop" << std::endl;
            item->GetPacket()->SetLocation(Packet::Location::DROP);
            return AdmissionCheckResult::DROP;
        }

        if (voqManager->GetNSramBufferOccupy(port, priority) + buffer_occupy 
            > alpha * onChipBuffer->GetNFreeOnChipBuffer()) {
            // DT drop
            // std::cout << "DT drop" << std::endl;
            item->GetPacket()->SetLocation(Packet::Location::DROP);
            return AdmissionCheckResult::DROP;
        }

        item->GetPacket()->SetLocation(Packet::Location::SRAM);
        return AdmissionCheckResult::ENQUEUE_SRAM;
    }
    
    if (status == VirtualOutputQueue::State::CONGEST) {
        if (onChipBuffer->GetNFreeOnChipBuffer() < buffer_occupy) {
            // no enough buffers
            // std::cout << "buffer overflow drop" << std::endl;
            item->GetPacket()->SetLocation(Packet::Location::DROP);
            return AdmissionCheckResult::DROP;
        }

        if (voqManager->GetNSramBufferOccupy(port, priority) + buffer_occupy 
            > alpha * onChipBuffer->GetNFreeOnChipBuffer()) {
            // DT drop
            // std::cout << "DT drop" << std::endl;
            item->GetPacket()->SetLocation(Packet::Location::DROP);
            return AdmissionCheckResult::DROP;
        }

        item->GetPacket()->SetLocation(Packet::Location::EVICT);
        return AdmissionCheckResult::ENQUEUE_DRAM;
    }

    // default drop
    item->GetPacket()->SetLocation(Packet::Location::DROP);
    return AdmissionCheckResult::DROP;
}

} // namespace ns3