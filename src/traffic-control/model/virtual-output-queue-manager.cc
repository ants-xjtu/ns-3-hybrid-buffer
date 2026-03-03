#include "virtual-output-queue-manager.h"
#include "eviction-control.h"
#include "hybrid-virtual-output-queue.h"
#include "unified-virtual-output-queue.h"
#include "traffic-manager.h"
#include "virtual-output-queue.h"
#include "ns3/object-factory.h"
#include <cstdint>
#include <string>

namespace ns3 
{

NS_LOG_COMPONENT_DEFINE("VirtualOutputQueueManager");

NS_OBJECT_ENSURE_REGISTERED(VirtualOutputQueueManager);

std::string
VirtualOutputQueueManager::ToString(QueueType type)
{
    switch (type) {
        case (VirtualOutputQueueManager::QueueType::HYBRID):
            return "Hybrid";
        case (VirtualOutputQueueManager::QueueType::UNIFIED):
            return "Unified";
        default:
            return "Unknown";
    }
}

TypeId
VirtualOutputQueueManager::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::VirtualOutputQueueManager")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<VirtualOutputQueueManager>()
            .AddAttribute(
                "PortNum",
                "Number of ports",
                UintegerValue(TrafficManager::MAX_PORT_NUM),
                MakeUintegerAccessor(&VirtualOutputQueueManager::SetNPort, &VirtualOutputQueueManager::GetNPort),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PORT_NUM))
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(TrafficManager::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&VirtualOutputQueueManager::SetNPriority, &VirtualOutputQueueManager::GetNPriority),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "QueueType",
                "Queue Type of underlying queue",
                EnumValue(VirtualOutputQueueManager::QueueType::HYBRID),
                MakeEnumAccessor(&VirtualOutputQueueManager::SetQueueType, &VirtualOutputQueueManager::GetQueueType),
                MakeEnumChecker(VirtualOutputQueueManager::QueueType::HYBRID, "Hybrid", 
                    VirtualOutputQueueManager::QueueType::UNIFIED, "Unified"))
            .AddAttribute("MaxSize",
                          "The max queue size",
                          QueueSizeValue(QueueSize("100MB")),
                          MakeQueueSizeAccessor(&VirtualOutputQueueManager::SetMaxSize, &VirtualOutputQueueManager::GetMaxSize),
                          MakeQueueSizeChecker())
            .AddTraceSource("PacketEnqueue",
                            "Enqueue a packet to VOQ",
                            MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketEnqueued),
                            "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource("PacketDequeue",
                            "Dequeue a packet from VOQ",
                            MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketDequeued),
                            "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource("PacketDrop",
                            "Drop one packet before enqueue",
                            MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketDropped),
                            "ns3::VirtualOutputQueueManager::TracedCallback")
            .AddTraceSource("PacketEvict",
                            "Evict a packet to dram",
                            MakeTraceSourceAccessor(&VirtualOutputQueueManager::m_tracePacketEvicted),
                            "ns3::VirtualOutputQueueManager::TracedCallback")
    ;

    return tid;
}

void
VirtualOutputQueueManager::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT_MSG(m_nPort > 0, "VirtualOutputQueueManager::DoInitialize: port number can not be 0");
    NS_ASSERT_MSG(m_nPriority > 0, "VirtualOutputQueueManager::DoInitialize: priority number can not be 0");

    if (m_voq.empty() || m_voq.size() != m_nPort) {
        m_voq.clear();
        m_voq.resize(m_nPort);
    }

    for (uint32_t port = 0; port < m_nPort; port++) {
        if (m_voq[port].empty() || m_voq[port].size() != m_nPriority) {
            m_voq[port].clear();
            m_voq[port].resize(m_nPriority);
        }
        
        for (uint32_t priority = 0; priority < m_nPriority; priority++) {
            if (m_voq[port][priority].empty() || m_voq[port][priority].size() != 1) {
                m_voq[port][priority].clear();
                m_voq[port][priority].resize(1);
            }
        }
    }
    
    for (uint32_t port = 0; port < m_nPort; port++) {
        for (uint32_t priority = 0; priority < m_nPriority; priority++) {
            // only support one queue per priority now
            if (GetInternalQueue(port, priority) == nullptr) {
                if (m_queueType == QueueType::HYBRID) {
                    AddInternalQueue(port,
                    priority,
                    CreateObjectWithAttributes<HybridVirtualOutputQueue>("MaxSize",
                                                    QueueSizeValue(GetMaxSize())));
                } else if (m_queueType == QueueType::UNIFIED) {
                    AddInternalQueue(port,
                    priority,
                    CreateObjectWithAttributes<UnifiedVirtualOutputQueue>("MaxSize",
                                                    QueueSizeValue(GetMaxSize())));
                } else {
                    NS_ASSERT_MSG(false, "VirtualOutputQueueManager::DoInitialize: unknown type");
                }
            }
            NS_ASSERT_MSG(m_voq[port][priority][0], "VirtualOutputQueueManager::DoInitialize: internal voq not set");
            // call voq initialize
            m_voq[port][priority][0]->Initialize();
        }
    }

    Object::DoInitialize();
}

void
VirtualOutputQueueManager::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_voq.clear();
    Object::DoDispose();
}

void
VirtualOutputQueueManager::AddInternalQueue(uint32_t port, uint32_t prio, Ptr<InternalQueue> queue)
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

    m_voq[port][prio][0] = queue;
}

Ptr<VirtualOutputQueue>
VirtualOutputQueueManager::GetInternalQueue(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    return m_voq[port][prio][0];
}

uint64_t
VirtualOutputQueueManager::GetNSramTotalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNSramTotalBytes: can not get voq");

    return voq->GetStats().GetNSramTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalBytes: can not get voq");

    return voq->GetStats().GetNTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNDramTotalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDramTotalBytes: can not get voq");

    return voq->GetStats().GetNDramTotalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNSramBufferOccupy(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNSramBufferOccupy: can not get voq");

    return voq->GetStats().GetNSramBufferOccupy();
}

uint64_t
VirtualOutputQueueManager::GetNDramBufferOccupy(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDramBufferOccupy: can not get voq");

    return voq->GetStats().GetNDramBufferOccupy();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDroppedBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedBytes: can not get voq");

    return voq->GetStats().GetNTotalDroppedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDroppedPackets(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDroppedPackets: can not get voq");

    return voq->GetStats().GetNTotalDroppedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalEnqueuedBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalEnqueuedBytes: can not get voq");

    return voq->GetStats().GetNTotalEnqueuedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalEnqueuedPackets(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalEnqueuedPackets: can not get voq");

    return voq->GetStats().GetNTotalEnqueuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDequeuedBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDequeuedBytes: can not get voq");

    return voq->GetStats().GetNTotalDequeuedBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalDequeuedPackets(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalDequeuedPackets: can not get voq");

    return voq->GetStats().GetNTotalDequeuedPackets();
}

uint64_t
VirtualOutputQueueManager::GetNTotalArrivalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalArrivalBytes: can not get voq");

    return voq->GetStats().GetNTotalArrivalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNTotalArrivalPackets(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNTotalArrivalPackets: can not get voq");

    return voq->GetStats().GetNTotalArrivalPackets();
}

uint64_t
VirtualOutputQueueManager::GetNArrivalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNArrivalBytes: can not get voq");

    return voq->GetStats().GetNArrivalBytes();
}

uint64_t
VirtualOutputQueueManager::GetNDequeudBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);
    
    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::GetNDequeudBytes: can not get voq");

    return voq->GetStats().GetNDequeudBytes();
}

void
VirtualOutputQueueManager::SetMaxSize(QueueSize size)
{
    NS_LOG_FUNCTION(this);
    m_maxSize = size;
}

QueueSize
VirtualOutputQueueManager::GetMaxSize() const
{
    NS_LOG_FUNCTION(this);
    return m_maxSize;
}

void
VirtualOutputQueueManager::SetState(uint32_t port, uint32_t prio, VirtualOutputQueue::State state)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");

    voq->SetState(state);
}

VirtualOutputQueue::State
VirtualOutputQueueManager::GetState(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");

    return voq->GetState();
}

bool
VirtualOutputQueueManager::TryEvictOneBatch(uint32_t port, uint32_t prio, uint64_t maxPackets, uint64_t maxBytes, std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");

    return voq->Evict(maxPackets, maxBytes, packetEvicted);
}

void
VirtualOutputQueueManager::DropBeforeEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);
    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t prio = item->GetPacket()->GetMmuUsedPriority();

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");

    voq->DropBeforeEnqueue(item);
}

void
VirtualOutputQueueManager::Enqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);
    uint32_t port = item->GetPacket()->GetMmuUsedPort();
    uint32_t prio = item->GetPacket()->GetMmuUsedPriority();
    // std::cout << "voq enqueue" << std::endl;

    Ptr<VirtualOutputQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");
    // std::cout << "got voq" << std::endl;

    bool ok = voq->Enqueue(item);
    NS_ASSERT_MSG(ok, "VirtualOutputQueueManager::Enqueue: voq enqueue failed");
    // std::cout << "voq enqueue done" << std::endl;

    if (!m_enqueueCallback.IsNull()) {
        // std::cout << "voq enqueue callback" << std::endl;
        m_enqueueCallback(port, item);
    }
}

bool
VirtualOutputQueueManager::Dequeue(uint32_t port, uint64_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);

    NS_ASSERT_MSG(items.empty(), "VirtualOutputQueueManager::Dequeue: items should be empty at begin");
    Ptr<VirtualOutputQueue> voq;
    // std::cout << "prio: " << m_nPriority << std::endl;
    bool ok = false;
    // 0 is the highest priority
    for (uint32_t prio = 0; prio < m_nPriority; prio++) {
        voq = GetInternalQueue(port, prio);
        NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::Enqueue: can not get voq");
        ok = voq->Dequeue(credit, items);
        if (ok && items.empty()) {
            // skip this empty queue
            // std::cout << "skip empty queue" << std::endl;
            continue;
        } else {
            // std::cout << "find one queue" << std::endl;
            break;
        }
    }
    return ok;
}

void
VirtualOutputQueueManager::Run(uint32_t port, uint64_t credit)
{
    NS_LOG_FUNCTION(this);

    std::vector<Ptr<QueueDiscItem>> items;

    while (true) {
        items.clear();
        bool ok = Dequeue(port, credit, items);
        if (ok && !items.empty()) {
            // send to egress
            m_send(port, items);
        } else {
            // can not send, stop
            break;
        }
    }
    // std::cout << "voq run finished" << std::endl;
}

void
VirtualOutputQueueManager::Evict()
{
    NS_LOG_FUNCTION(this);
    Ptr<EvictionControl> evict_control = GetObject<EvictionControl>();
    
    std::vector<Ptr<QueueDiscItem>> items;

    while (true) {
        items.clear();
        bool ok = evict_control->CheckEviction(items);
        if (ok) {
            // evict to dram
            m_evict(items);
        } else {
            // can not evict, stop
            break;
        }
    }
}

void
VirtualOutputQueueManager::UpdateAgerageQueueLength(double alpha)
{
    NS_LOG_FUNCTION(this);
    for (uint32_t port = 0; port < m_nPort; port++) {
        for (uint32_t prio = 0; prio < m_nPriority; prio++) {
            Ptr<InternalQueue> voq = GetInternalQueue(port, prio);
            NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::UpdateAgerageQueueLength: can not get voq");
            voq->UpdateAgerageQueueLength(alpha);
        }
    }
}

uint64_t
VirtualOutputQueueManager::GetAverageTotalBytes(uint32_t port, uint32_t prio) const
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::UpdateAgerageQueueLength: can not get voq");
    return voq->GetStats().GetAverageTotalBytes();
}

void
VirtualOutputQueueManager::ClearDequeuedBytes(uint32_t port, uint32_t prio)
{
    NS_LOG_FUNCTION(this);
    
    Ptr<InternalQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::UpdateAgerageQueueLength: can not get voq");
    voq->ClearDequeuedBytes();
}

void
VirtualOutputQueueManager::ClearArrivalBytes(uint32_t port, uint32_t prio)
{
    NS_LOG_FUNCTION(this);

    Ptr<InternalQueue> voq = GetInternalQueue(port, prio);
    NS_ASSERT_MSG(voq, "VirtualOutputQueueManager::UpdateAgerageQueueLength: can not get voq");
    voq->ClearArrivalBytes();
}

void
VirtualOutputQueueManager::SetSendCallback(VirtualOutputQueueManager::SendCallback func)
{
    NS_LOG_FUNCTION(this);
    m_send = func;
}

void
VirtualOutputQueueManager::SetEvictCallback(VirtualOutputQueueManager::EvictCallback func)
{
    NS_LOG_FUNCTION(this);
    m_evict = func;
}

void
VirtualOutputQueueManager::SetEnqueueCallback(VirtualOutputQueueManager::EnqueueCallback func)
{
    NS_LOG_FUNCTION(this);
    m_enqueueCallback = func;
}

void 
VirtualOutputQueueManager::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_nPort = nPort;
}

uint32_t 
VirtualOutputQueueManager::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

void 
VirtualOutputQueueManager::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_nPriority = nPriority;
}

uint32_t 
VirtualOutputQueueManager::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void
VirtualOutputQueueManager::PacketDropped(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketDropped(item->GetPacket()->GetMmuUsedPort(), item->GetPacket()->GetMmuUsedPriority(), GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketEnqueued(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketEnqueued(item->GetPacket()->GetMmuUsedPort(), item->GetPacket()->GetMmuUsedPriority(), GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketDequeued(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketDequeued(item->GetPacket()->GetMmuUsedPort(), item->GetPacket()->GetMmuUsedPriority(), GetObject<Node>());
}

void
VirtualOutputQueueManager::PacketEvicted(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    m_tracePacketEvicted(item->GetPacket()->GetMmuUsedPort(), item->GetPacket()->GetMmuUsedPriority(), GetObject<Node>());
}

void
VirtualOutputQueueManager::SetQueueType(QueueType type)
{
    NS_LOG_FUNCTION(this);
    m_queueType = type;
}

VirtualOutputQueueManager::QueueType
VirtualOutputQueueManager::GetQueueType() const
{
    NS_LOG_FUNCTION(this);
    return m_queueType;
}

} // namespace ns3