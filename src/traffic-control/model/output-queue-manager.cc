#include "output-queue-manager.h"
#include "ns3/pointer.h"
#include "ns3/simulator.h"
#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace
{

bool
HbStallTraceEnabled()
{
    const char* value = std::getenv("HB_STALL_TRACE");
    return value && value[0] != '\0' && !(value[0] == '0' && value[1] == '\0');
}

bool
HbStallTraceNow()
{
    if (!HbStallTraceEnabled())
    {
        return false;
    }

    static const int64_t afterNs = []() {
        const char* value = std::getenv("HB_STALL_TRACE_AFTER_NS");
        return value ? std::strtoll(value, nullptr, 10) : 0;
    }();

    return ns3::Simulator::Now().GetNanoSeconds() >= afterNs;
}

} // namespace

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
        .AddAttribute("CreditSize",
            "Credit Size",
            UintegerValue(OutputQueueManager::DEFAULT_CREDIT_SIZE),
            MakeUintegerAccessor(&OutputQueueManager::SetCreditSize, &OutputQueueManager::GetCreditSize),
            MakeUintegerChecker<uint32_t>())
        .AddAttribute("EgressBufferSize",
            "Egress Buffer Size per port",
            UintegerValue(OutputQueueManager::DEFAULT_EGRESS_BUFFER_SIZE),
            MakeUintegerAccessor(&OutputQueueManager::SetEgressBufferSize, &OutputQueueManager::GetEgressBufferSize),
            MakeUintegerChecker<uint32_t>())
        .AddTraceSource("EgressBufferUsage",
            "Trace Egress Buffer Usage",
            MakeTraceSourceAccessor(&OutputQueueManager::m_traceEgressBufferUsage),
            "ns3::OutputQueueManager::TracedCallback")
        ;

    return tid;
}

OutputQueueManager::Stats::Stats()
    : egressBufferOccupy(0)
{
    NS_LOG_FUNCTION(this);
}

const OutputQueueManager::Stats&
OutputQueueManager::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

OutputQueueManager::OutputQueueManager()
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
    NS_ASSERT_MSG(success, "OutputQueueManager::Enqueue: oq enqueue failed");
    // if (!success) {
    //     NS_LOG_ERROR("OutputQueueManager: enqueue failed!");
    //     // std::cout << Simulator::Now() << " port: " << m_portId << " drop qdisc" << std::endl;
    //     return false;
    // }

    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] oqm-enqueue"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " port=" << m_portId
                  << " uid=" << item->GetPacket()->GetUid()
                  << " bundle=" << item->GetPacket()->GetDramBundleId()
                  << " read_complete=" << item->GetPacket()->GetTmReadComplete()
                  << " queue_size=" << m_queueDisc->GetCurrentSize().GetValue()
                  << " egress_occupy=" << m_stats.egressBufferOccupy
                  << " egress_remain=" << GetEgressBufferRemain()
                  << std::endl;
    }

    // dequeue batch to net device
    m_queueDisc->Run();

    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] oqm-run-after-enqueue"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " port=" << m_portId
                  << " uid=" << item->GetPacket()->GetUid()
                  << " bundle=" << item->GetPacket()->GetDramBundleId()
                  << " read_complete=" << item->GetPacket()->GetTmReadComplete()
                  << " queue_size=" << m_queueDisc->GetCurrentSize().GetValue()
                  << " egress_occupy=" << m_stats.egressBufferOccupy
                  << " egress_remain=" << GetEgressBufferRemain()
                  << std::endl;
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

    uint32_t creditRemain = m_creditSize;
    uint64_t egressRemain = GetEgressBufferRemain();
    if (!m_sendCredit.IsNull() && egressRemain >= m_creditSize) {
        if (HbStallTraceNow())
        {
            std::cout << "[HB_STALL] oqm-credit-grant"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " port=" << m_portId
                      << " credit_size=" << m_creditSize
                      << " egress_occupy_before=" << m_stats.egressBufferOccupy
                      << " egress_remain_before=" << egressRemain
                      << std::endl;
        }
        m_stats.egressBufferOccupy += m_creditSize;
        m_sendCredit(m_portId, creditRemain);
        // std::cout << "credit remain: " << creditRemain << std::endl;
        NS_ASSERT_MSG(m_stats.egressBufferOccupy >= creditRemain, "OutputQueueManager::CreditGrant: credit size error");
        if (m_stats.egressBufferOccupy < creditRemain) {
            std::cout << Simulator::Now() << " credit usage: " << m_stats.egressBufferOccupy << ", " << creditRemain << std::endl;
        }
        m_stats.egressBufferOccupy -= creditRemain;
        if (HbStallTraceNow())
        {
            std::cout << "[HB_STALL] oqm-credit-return"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " port=" << m_portId
                      << " credit_unused=" << creditRemain
                      << " egress_occupy_after=" << m_stats.egressBufferOccupy
                      << " egress_remain_after=" << GetEgressBufferRemain()
                      << std::endl;
        }
        
        // if (m_stats.egressBufferOccupy > m_queueDisc->GetCurrentSize().GetValue()) {
        //     std::cout << Simulator::Now() << "credit usage: " << m_stats.egressBufferOccupy << ", " << m_queueDisc->GetCurrentSize() << std::endl;
        // }
    } else if (HbStallTraceNow()) {
        std::cout << "[HB_STALL] oqm-credit-skip"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " port=" << m_portId
                  << " credit_size=" << m_creditSize
                  << " egress_occupy=" << m_stats.egressBufferOccupy
                  << " egress_remain=" << egressRemain
                  << " has_callback=" << !m_sendCredit.IsNull()
                  << std::endl;
    }

    m_traceEgressBufferUsage(m_portId);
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
    uint64_t beforeOccupy = m_stats.egressBufferOccupy;
    m_stats.egressBufferOccupy -= item->GetSize();
    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] oqm-packet-dequeued"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " port=" << m_portId
                  << " uid=" << item->GetPacket()->GetUid()
                  << " size=" << item->GetSize()
                  << " egress_occupy_before=" << beforeOccupy
                  << " egress_occupy_after=" << m_stats.egressBufferOccupy
                  << " egress_remain_after=" << GetEgressBufferRemain()
                  << std::endl;
    }
    // m_traceEgressBufferUsage(m_portId);
    Simulator::ScheduleNow(&OutputQueueManager::CreditGrant, this);
}

void
OutputQueueManager::SetCreditSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_creditSize = size;
}

uint32_t
OutputQueueManager::GetCreditSize() const
{
    NS_LOG_FUNCTION(this);
    return m_creditSize;
}

void
OutputQueueManager::SetEgressBufferSize(uint64_t size)
{
    NS_LOG_FUNCTION(this);
    m_egressBufferSize = size;
}

uint64_t
OutputQueueManager::GetEgressBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_egressBufferSize;
}

uint64_t
OutputQueueManager::GetEgressBufferOccupy() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.egressBufferOccupy;
}

uint64_t
OutputQueueManager::GetEgressBufferRemain() const
{
    NS_LOG_FUNCTION(this);
    return m_egressBufferSize - m_stats.egressBufferOccupy;
}

}
