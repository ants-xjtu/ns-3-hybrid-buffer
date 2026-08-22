#include "virtual-output-queue-manager.h"

#include "ns3/object-factory.h"
#include "ns3/uinteger.h"

#include <cstdint>
#include <string>

namespace ns3 
{

NS_LOG_COMPONENT_DEFINE("VirtualOutputQueueManager");

NS_OBJECT_ENSURE_REGISTERED(VirtualOutputQueueManager);

TypeId
VirtualOutputQueueManager::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::VirtualOutputQueueManager")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<VirtualOutputQueueManager>()
            .AddAttribute("VOQNum",
                          "Total Number of VOQs",
                          UintegerValue(VirtualOutputQueueManager::MAX_VOQ_NUM),
                          MakeUintegerAccessor(&VirtualOutputQueueManager::SetNVOQ,
                                               &VirtualOutputQueueManager::GetNVOQ),
                          MakeUintegerChecker<uint32_t>(1, VirtualOutputQueueManager::MAX_VOQ_NUM))
            .AddTraceSource(
                "PacketEnqueue",
                "Enqueue a packet to VOQ",
                MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketEnqueued),
                "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource(
                "PacketDequeue",
                "Dequeue a packet from VOQ",
                MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketDequeued),
                "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource(
                "PacketDrop",
                "Drop one packet before enqueue",
                MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketDropped),
                "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource(
                "PacketEvict",
                "Evict a packet to dram",
                MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketEvicted),
                "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource(
                "CongestedVoqCount",
                "Current number of VOQs in the CONGEST state",
                MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_traceCongestedVoqCount),
                "ns3::VirtualOutputQueueManager::TracedCallback");

    return tid;
}

void
VirtualOutputQueueManager::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(m_voqTable.size() == m_nVOQ, 
        "VirtualOutputQueueManager::DoInitialize: voq num mismatch");

    m_nCongestedVOQ = 0;
    for (uint32_t i = 0; i < GetNVOQ(); i++) {
        Ptr<VirtualOutputQueue> voq = GetInternalQueue(i);
        NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::DoInitialize: can not get voq");
        if (voq->GetState() == State::CONGEST)
        {
            ++m_nCongestedVOQ;
        }
        voq->Initialize();
    }
    
    Object::DoInitialize();
}

void
VirtualOutputQueueManager::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_voqTable.clear();
    m_nCongestedVOQ = 0;
    Object::DoDispose();
}

void
VirtualOutputQueueManager::AddInternalQueue(Ptr<InternalQueue> queue)
{
    NS_LOG_FUNCTION(this);

    // connect trace
    queue->TraceConnectWithoutContext(
        "PacketDrop",
        MakeCallback(&VirtualOutputQueueManager::PacketDropped, this));
    queue->TraceConnectWithoutContext(
        "PacketEnqueue",
        MakeCallback(&VirtualOutputQueueManager::PacketEnqueued, this));
    queue->TraceConnectWithoutContext(
        "PacketDequeue",
        MakeCallback(&VirtualOutputQueueManager::PacketDequeued, this));
    queue->TraceConnectWithoutContext(
        "PacketEvict",
        MakeCallback(&VirtualOutputQueueManager::PacketEvicted, this));

    m_voqTable.emplace_back(queue);
}

Ptr<VirtualOutputQueue>
VirtualOutputQueueManager::GetInternalQueue(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(id < GetNVOQ(), "VirtualOutputQueueManager::GetInternalQueue: index overflow");
    return m_voqTable[id];
}

uint64_t
VirtualOutputQueueManager::GetNSramTotalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNSramTotalBytes: can not get voq");

    return voq->GetNSramTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalBytes: can not get voq");

    return voq->GetNTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNDramTotalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDramTotalBytes: can not get voq");

    return voq->GetNDramTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNSramTotalPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNSramTotalPackets: can not get voq");

    return voq->GetNSramTotalPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalPackets: can not get voq");

    return voq->GetNTotalPackets();
}

uint64_t
VirtualOutputQueueManager::GetNDramTotalPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDramTotalPackets: can not get voq");

    return voq->GetNDramTotalPackets();
}

uint64_t
VirtualOutputQueueManager::GetNSramBufferOccupy(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNSramBufferOccupy: can not get voq");

    return voq->GetNSramBufferOccupy();
}

uint64_t
VirtualOutputQueueManager::GetNDramBufferOccupy(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDramBufferOccupy: can not get voq");

    return voq->GetNDramBufferOccupy();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDroppedBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedBytes: can not get voq");

    return voq->GetNTotalDroppedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDroppedPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedPackets: can not get voq");

    return voq->GetNTotalDroppedPackets();
}

uint64_t 
VirtualOutputQueueManager::GetAverageTotalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedPackets: can not get voq");

    return voq->GetAverageTotalBytes();
}

void
VirtualOutputQueueManager::UpdateAgerageTotalBytes(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedPackets: can not get voq");

    voq->UpdateAgerageTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalEnqueuedBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalEnqueuedBytes: can not get voq");

    return voq->GetNTotalEnqueuedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalEnqueuedPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalEnqueuedPackets: can not get voq");

    return voq->GetNTotalEnqueuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDequeuedBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDequeuedBytes: can not get voq");

    return voq->GetNTotalDequeuedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDequeuedPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDequeuedPackets: can not get voq");

    return voq->GetNTotalDequeuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNSramUniqueDequeuedPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq,
                  "VirtualOutputQueueManager::GetNSramUniqueDequeuedPackets: can not get voq");

    return voq->GetNSramUniqueDequeuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNDramUniqueDequeuedPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq,
                  "VirtualOutputQueueManager::GetNDramUniqueDequeuedPackets: can not get voq");

    return voq->GetNDramUniqueDequeuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalArrivalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalArrivalBytes: can not get voq");

    return voq->GetNTotalArrivalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalArrivalPackets(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalArrivalPackets: can not get voq");

    return voq->GetNTotalArrivalPackets();
}

uint64_t
VirtualOutputQueueManager::GetNPeriodArrivalBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNPeriodArrivalBytes: can not get voq");

    return voq->GetNPeriodArrivalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNPeriodDequeudBytes(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNPeriodDequeudBytes: can not get voq");

    return voq->GetNPeriodDequeudBytes();
}

void
VirtualOutputQueueManager::DropBeforeEnqueue(Ptr<QueueDiscItem> item, uint32_t id)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::DropBeforeEnqueue: can not get voq");

    voq->DropBeforeEnqueue(item);
}

void
VirtualOutputQueueManager::Enqueue(Ptr<QueueDiscItem> item, uint32_t id)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");

    bool ok = voq->Enqueue(item);
    NS_ASSERT_MSG(ok, "VirtualOutputQueueManager::Enqueue: voq enqueue failed");
}

void
VirtualOutputQueueManager::ClearNPeriodDequeuedBytes(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::ClearNPeriodDequeuedBytes: can not get voq");
    voq->ClearNPeriodDequeuedBytes();
}

void
VirtualOutputQueueManager::ClearNPeriodArrivalBytes(uint32_t id)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::ClearNPeriodDequeuedBytes: can not get voq");
    voq->ClearNPeriodArrivalBytes();
}

void
VirtualOutputQueueManager::PacketDropped(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketDropped(id, GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketEnqueued(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketEnqueued(id, GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketDequeued(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketDequeued(id, GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketEvicted(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketEvicted(id, GetObject<Node>());
}

void
VirtualOutputQueueManager::SetNVOQ(uint32_t num) {
    NS_LOG_FUNCTION(this);
    m_nVOQ = num;
}

uint32_t
VirtualOutputQueueManager::GetNVOQ() const
{
    NS_LOG_FUNCTION(this);
    return m_nVOQ;
}

void 
VirtualOutputQueueManager::SetLastRank(uint32_t id, uint64_t rank)
{
    NS_LOG_FUNCTION(this);
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetLastRank: can not get voq");
    voq->SetLastRank(rank);
}

uint64_t 
VirtualOutputQueueManager::GetLastRank(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetLastRank: can not get voq");
    return voq->GetLastRank();
}

void 
VirtualOutputQueueManager::SetStep(uint32_t id, uint32_t step)
{
    NS_LOG_FUNCTION(this);
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetStep: can not get voq");
    voq->SetStep(step);
}

uint64_t 
VirtualOutputQueueManager::GetStep(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetStep: can not get voq");
    return voq->GetStep();
}

const VirtualOutputQueueManager::Stats& 
VirtualOutputQueueManager::GetStats(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    Ptr<InternalQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetStats: can not get voq");
    return voq->GetStats();
}

void
VirtualOutputQueueManager::SetState(uint32_t id, State state)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetState: can not get voq");

    State oldState = voq->GetState();
    if (oldState == state)
    {
        return;
    }

    voq->SetState(state);

    if (state == State::CONGEST)
    {
        ++m_nCongestedVOQ;
    }
    else
    {
        NS_ASSERT_MSG(m_nCongestedVOQ > 0,
                      "VirtualOutputQueueManager::SetState: congested VOQ count underflow");
        --m_nCongestedVOQ;
    }

    m_traceCongestedVoqCount(m_nCongestedVOQ, GetObject<Node>());
}

VirtualOutputQueueManager::State
VirtualOutputQueueManager::GetState(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetState: can not get voq");

    return voq->GetState();
}

uint32_t
VirtualOutputQueueManager::GetNCongestedVOQ() const
{
    NS_LOG_FUNCTION(this);
    return m_nCongestedVOQ;
}

void 
VirtualOutputQueueManager::SetMaxQueueSize(uint32_t id, uint64_t size)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetMaxQueueSize: can not get voq");

    voq->SetMaxQueueSize(size);
}

uint64_t 
VirtualOutputQueueManager::GetMaxQueueSize(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetMaxQueueSize: can not get voq");

    return voq->GetMaxQueueSize();
}

void 
VirtualOutputQueueManager::SetAverageFactor(uint32_t id, double factor)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetAverageFactor: can not get voq");

    voq->SetAverageFactor(factor);
}

double 
VirtualOutputQueueManager::GetAverageFactor(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetAverageFactor: can not get voq");

    return voq->GetAverageFactor();
}

void 
VirtualOutputQueueManager::SetSramOnlyFlag(uint32_t id, bool flag)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetSramOnlyFlag: can not get voq");

    voq->SetSramOnlyFlag(flag);
}

bool 
VirtualOutputQueueManager::GetSramOnlyFlag(uint32_t id) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetSramOnlyFlag: can not get voq");

    return voq->GetSramOnlyFlag();
}

void 
VirtualOutputQueueManager::SetEvictHighTh(uint32_t id, uint64_t th)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetEvictHighTh: can not get voq");

    voq->SetEvictHighTh(th);
}
    
uint64_t 
VirtualOutputQueueManager::GetEvictHighTh(uint32_t id)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetEvictHighTh: can not get voq");

    return voq->GetEvictHighTh();
}

void 
VirtualOutputQueueManager::SetEvictLowTh(uint32_t id, uint64_t th)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetEvictLowTh: can not get voq");

    voq->SetEvictLowTh(th);
}
    
uint64_t 
VirtualOutputQueueManager::GetEvictLowTh(uint32_t id)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetEvictLowTh: can not get voq");

    return voq->GetEvictLowTh();
}

Ptr<DramBundle> 
VirtualOutputQueueManager::GetDramBundle(uint32_t id) const
{
    NS_LOG_FUNCTION(this);
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetDramBundle: can not get voq");
    return voq->GetDramBundle();
}

void 
VirtualOutputQueueManager::SetDramBundle(uint32_t id, Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(id);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::SetDramBundle: can not get voq");
    voq->SetDramBundle(bundle);
}

} // namespace ns3