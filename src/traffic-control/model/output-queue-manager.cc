#include "output-queue-manager.h"
#include "ns3/pointer.h"
#include "ns3/simulator.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("OutputQueueManager");

NS_OBJECT_ENSURE_REGISTERED(OutputQueueManager);

TypeId
OutputQueueManager::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::OutputQueueManager")
        .SetParent<Object>()
        .SetGroupName("TrafficControl")
        .AddConstructor<OutputQueueManager>()
        .AddAttribute("QueueDisc",
            "The queue disc attached to the class",
            PointerValue(),
            MakePointerAccessor(&OutputQueueManager::m_queueDisc),
            MakePointerChecker<QueueDisc>())
            .AddAttribute("Port",
                "Output Port Number",
                UintegerValue(0),
                MakeUintegerAccessor(&OutputQueueManager::SetPortId, &OutputQueueManager::GetPortId),
                MakeUintegerChecker<uint32_t>())
            .AddTraceSource("PacketDequeue",
                "Send a packet to netdevice",
                MakeTraceSourceAccessor(&OutputQueueManager::m_tracePortSend),
                "ns3::OutputQueueManager::TracedCallback")
    ;

    return tid;
}

OutputQueueManager::OutputQueueManager()
    : m_needWake(false)
{
    NS_LOG_FUNCTION(this);
}

OutputQueueManager::~OutputQueueManager()
{
    NS_LOG_FUNCTION(this);
}

void
OutputQueueManager::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_queueDisc = nullptr;
    Object::DoDispose();
}

void
OutputQueueManager::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(m_queueDisc, "OutputQueueManager::DoInitialize: queue disc not set");
    Object::DoInitialize();
}

void
OutputQueueManager::SetRootQueueDisc(Ptr<QueueDisc> queueDisc)
{
    NS_LOG_FUNCTION(this);
    m_queueDisc = queueDisc;

    // connect trace
    m_queueDisc->TraceConnectWithoutContext("Dequeue", 
        MakeCallback(&OutputQueueManager::PacketDequeued, this));
}

bool
OutputQueueManager::Enqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    // std::cout << "oq enqueue" << std::endl;
    bool success = m_queueDisc->Enqueue(item);
    if (!success) {
        NS_LOG_ERROR("OutputQueueManager: enqueue failed!");
        return false;
    }

    // dequeue batch to net device
    m_queueDisc->Run();

    // update flag
    QueueSize size = m_queueDisc->GetMaxSize();
    if (size.GetUnit() == QueueSizeUnit::PACKETS) {
        if (m_queueDisc->GetNPackets() + 16 > size.GetValue()) {
            // minimal 16 packets
            m_needWake = true;
        }
    } else {
        if (m_queueDisc->GetNBytes() + 8192 > size.GetValue()) {
            // minimal 8KB room left
            m_needWake = true;
        }
    }

    return true; 
}

Ptr<QueueDisc>
OutputQueueManager::GetRootQueueDisc()
{
    NS_LOG_FUNCTION(this);
    return m_queueDisc;
}

void
OutputQueueManager::SetPortId(uint32_t portId)
{
    NS_LOG_FUNCTION(this);
    m_portId = portId;
}

uint32_t
OutputQueueManager::GetPortId() const
{
    NS_LOG_FUNCTION(this);
    return m_portId;
}

void
OutputQueueManager::CreditGrant()
{
    NS_LOG_FUNCTION(this);
    
    NS_ASSERT(m_queueDisc->GetMaxSize().GetUnit() == QueueSizeUnit::BYTES);
    uint64_t credit_value = m_queueDisc->GetMaxSize().GetValue() - m_queueDisc->GetNBytes();

    if (!m_sendCredit.IsNull()) {
        m_sendCredit(m_portId, credit_value);
    }
}

void
OutputQueueManager::CreditRequest()
{
    NS_LOG_FUNCTION(this);
    CreditGrant();
}

void
OutputQueueManager::SetSendCreditCallback(OutputQueueManager::SendCreditCallback func)
{
    NS_LOG_FUNCTION(this);
    m_sendCredit = func;
}

void
OutputQueueManager::Run()
{
    // std::cout << "oq run" << std::endl;
    NS_LOG_FUNCTION(this);
    m_queueDisc->Run();
}

void
OutputQueueManager::PacketDequeued(Ptr<const QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    m_tracePortSend(item);

    if (m_portId == 1) {
        static Time time(0);
        auto now = Simulator::Now();
        Time delay = now - time;
        if (delay > Time("120ns")) {
            std::cout << "large delay: " << delay << " at time: " << now << std::endl;
        }
        time = now;
    }

    Simulator::ScheduleNow(&OutputQueueManager::CreditGrant, this);

    // if (m_needWake) {
    //     // wake up: fetch next batch packets from voq
    //     // add this to the end of event list
    //     Simulator::ScheduleNow(&OutputQueueManager::CreditGrant, this);
    //     // switch to false, prevent wake up storm
    //     m_needWake = false;
    // }
}

}