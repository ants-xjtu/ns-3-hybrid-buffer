#include "credit-scheduler.h"
#include "virtual-output-queue.h"

#include "ns3/simulator.h"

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

const char*
HbPolicyName(ns3::ScheduleNode::Policy policy)
{
    switch (policy)
    {
    case ns3::ScheduleNode::Policy::RR:
        return "rr";
    case ns3::ScheduleNode::Policy::SP:
        return "sp";
    }
    return "unknown";
}

void
HbLogLeafScheduleBefore(ns3::ScheduleNode::Policy policy,
                        uint32_t childIndex,
                        ns3::Ptr<ns3::VirtualOutputQueue> voq,
                        uint32_t credit,
                        uint32_t itemsBefore)
{
    if (!HbStallTraceNow())
    {
        return;
    }

    ns3::Ptr<ns3::VirtualOutputQueue::InternalQueue> queue = voq->GetPrimaryQueue();
    bool queueEmpty = true;
    ns3::Ptr<const ns3::QueueDiscItem> head = nullptr;
    if (queue)
    {
        queueEmpty = queue->IsEmpty();
        if (!queueEmpty)
        {
            head = queue->Peek();
        }
    }

    std::cout << "[HB_STALL] leaf-schedule-before"
              << " time_ns=" << ns3::Simulator::Now().GetNanoSeconds()
              << " policy=" << HbPolicyName(policy)
              << " child_index=" << childIndex
              << " voq=" << voq->GetId()
              << " voq_type=" << voq->GetInstanceTypeId().GetName()
              << " credit=" << credit
              << " items_before=" << itemsBefore
              << " voq_state=" << static_cast<uint32_t>(voq->GetState())
              << " voq_sram_bytes=" << voq->GetNSramTotalBytes()
              << " voq_dram_bytes=" << voq->GetNDramTotalBytes()
              << " voq_total_bytes=" << voq->GetNTotalBytes()
              << " voq_sram_pkts=" << voq->GetNSramTotalPackets()
              << " voq_dram_pkts=" << voq->GetNDramTotalPackets()
              << " voq_total_pkts=" << voq->GetNTotalPackets()
              << " queue_null=" << (queue == nullptr)
              << " queue_empty=" << queueEmpty;
    if (head)
    {
        std::cout << " head_uid=" << head->GetPacket()->GetUid()
                  << " head_size=" << head->GetSize()
                  << " head_location=" << static_cast<uint32_t>(head->GetPacket()->GetLocation())
                  << " head_bundle=" << head->GetPacket()->GetDramBundleId()
                  << " head_port=" << head->GetPacket()->GetTmDstPort()
                  << " head_tc=" << head->GetPacket()->GetTmTrafficClass()
                  << " head_rank=" << head->GetPacket()->GetRank()
                  << " head_sram_occupy=" << head->GetPacket()->GetSramBufferOccupy()
                  << " head_wcache_occupy=" << head->GetPacket()->GetWcacheChunckOccupy()
                  << " head_read_complete=" << head->GetPacket()->GetTmReadComplete();
    }
    std::cout << std::endl;
}

} // namespace

namespace ns3 {

NS_LOG_COMPONENT_DEFINE("ScheduleNode");
NS_OBJECT_ENSURE_REGISTERED(ScheduleNode);
NS_OBJECT_ENSURE_REGISTERED(InternalNode);
NS_OBJECT_ENSURE_REGISTERED(LeafNode);

TypeId 
ScheduleNode::GetTypeId()
{
    static TypeId tid = TypeId("ns3::ScheduleNode")
        .SetParent<Object>()
        .SetGroupName("TrafficControl")
    ;
    return tid;
}

ScheduleNode::ScheduleNode()
    : m_rrIndex(0)
{
    NS_LOG_FUNCTION(this);
}

ScheduleNode::~ScheduleNode()
{
    NS_LOG_FUNCTION(this);
}

void 
ScheduleNode::SetPolicy(Policy policy) 
{ 
    NS_LOG_FUNCTION(this);
    m_policy = policy; 
}

ScheduleNode::Policy
ScheduleNode::GetPolicy() const 
{ 
    NS_LOG_FUNCTION(this);
    return m_policy; 
}

bool 
ScheduleNode::Schedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);
    return DoSchedule(credit, items);
}

bool 
ScheduleNode::Schedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items)
{
    NS_LOG_FUNCTION(this);
    return DoSchedule(size, num, items);
}

InternalNode::InternalNode()
{
    NS_LOG_FUNCTION(this);
}

InternalNode::~InternalNode() 
{
    NS_LOG_FUNCTION(this);
}

TypeId 
InternalNode::GetTypeId()
{
    static TypeId tid = TypeId("ns3::InternalNode")
        .SetParent<ScheduleNode>()
        .SetGroupName("TrafficControl")
        .AddConstructor<InternalNode>()
    ;
    return tid;
}

void 
InternalNode::AddChild(Ptr<ScheduleNode> child)
{
    NS_LOG_FUNCTION(this);
    m_children.emplace_back(child);
}

Ptr<ScheduleNode> 
InternalNode::GetChild(uint32_t index) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(index < m_children.size(), "InternalNode::GetChild: index overflow");
    return m_children[index];
}

bool 
InternalNode::DoSchedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    if (m_children.empty()) {
        return false;
    }

    if (m_policy == Policy::RR) {
        uint32_t startIdx = m_rrIndex;
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            uint32_t current = (startIdx + i) % m_children.size();
            if (m_children[current]->Schedule(credit, items)) {
                m_rrIndex = (current + 1) % m_children.size();
                return true;
            }
        }
    } 
    
    if (m_policy == Policy::SP) {
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            if (m_children[i]->Schedule(credit, items)) {
                return true;
            }
        }
    }

    return false;
}

bool 
InternalNode::DoSchedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items)
{
    if (m_children.empty()) {
        return false;
    }

    if (m_policy == Policy::RR) {
        uint32_t startIdx = m_rrIndex;
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            uint32_t current = (startIdx + i) % m_children.size();
            if (m_children[current]->Schedule(size, num, items)) {
                m_rrIndex = (current + 1) % m_children.size();
                return true;
            }
        }
    } 
    
    if (m_policy == Policy::SP) {
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            if (m_children[i]->Schedule(size, num, items)) {
                return true;
            }
        }
    }

    return false;
}

TypeId 
LeafNode::GetTypeId()
{
    static TypeId tid = TypeId("ns3::LeafNode")
        .SetParent<ScheduleNode>()
        .SetGroupName("TrafficControl")
        .AddConstructor<LeafNode>()
    ;
    return tid;
}

LeafNode::LeafNode()
{
    NS_LOG_FUNCTION(this);
}

LeafNode::~LeafNode() 
{
    NS_LOG_FUNCTION(this);
}

void 
LeafNode::AddChild(Ptr<VirtualOutputQueue> child)
{
    NS_LOG_FUNCTION(this);
    m_children.emplace_back(child);
}

Ptr<VirtualOutputQueue> 
LeafNode::GetChild(uint32_t index) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(index < m_children.size(), "InternalNode::GetChild: index overflow");
    return m_children[index];
}

bool 
LeafNode::DoSchedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items)
{
    if (m_children.empty()) {
        return false;
    }

    if (m_policy == Policy::RR) {
        uint32_t startIdx = m_rrIndex;
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            uint32_t current = (startIdx + i) % m_children.size();
            
            Ptr<VirtualOutputQueue> voq = m_children[current];
            uint32_t creditBefore = credit;
            uint32_t itemsBefore = items.size();
            HbLogLeafScheduleBefore(m_policy, current, voq, creditBefore, itemsBefore);
            bool ok = voq->Dequeue(credit, items);
            if (HbStallTraceNow())
            {
                std::cout << "[HB_STALL] leaf-schedule-attempt"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds()
                          << " policy=" << HbPolicyName(m_policy)
                          << " child_index=" << current
                          << " voq=" << voq->GetId()
                          << " voq_type=" << voq->GetInstanceTypeId().GetName()
                          << " ok=" << ok
                          << " items_added=" << (items.size() - itemsBefore)
                          << " credit_before=" << creditBefore
                          << " credit_after=" << credit
                          << " voq_state=" << static_cast<uint32_t>(voq->GetState())
                          << " voq_sram_bytes=" << voq->GetNSramTotalBytes()
                          << " voq_dram_bytes=" << voq->GetNDramTotalBytes()
                          << " voq_total_bytes=" << voq->GetNTotalBytes()
                          << std::endl;
            }
            if (ok && !items.empty()) {
                m_rrIndex = (current + 1) % m_children.size();
                return true;
            }
            if (ok) {
                return false;
            }
        }
    } else if (m_policy == Policy::SP) {
        for (uint32_t i = 0; i < m_children.size(); ++i) {           
            Ptr<VirtualOutputQueue> voq = m_children[i];
            uint32_t creditBefore = credit;
            uint32_t itemsBefore = items.size();
            HbLogLeafScheduleBefore(m_policy, i, voq, creditBefore, itemsBefore);
            bool ok = voq->Dequeue(credit, items);
            if (HbStallTraceNow())
            {
                std::cout << "[HB_STALL] leaf-schedule-attempt"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds()
                          << " policy=" << HbPolicyName(m_policy)
                          << " child_index=" << i
                          << " voq=" << voq->GetId()
                          << " voq_type=" << voq->GetInstanceTypeId().GetName()
                          << " ok=" << ok
                          << " items_added=" << (items.size() - itemsBefore)
                          << " credit_before=" << creditBefore
                          << " credit_after=" << credit
                          << " voq_state=" << static_cast<uint32_t>(voq->GetState())
                          << " voq_sram_bytes=" << voq->GetNSramTotalBytes()
                          << " voq_dram_bytes=" << voq->GetNDramTotalBytes()
                          << " voq_total_bytes=" << voq->GetNTotalBytes()
                          << std::endl;
            }
            if (ok && !items.empty()) {
                return true;
            }
            if (ok) {
                return false;
            }
        }
    } else {
        return false;
    }

    return false;
}

bool 
LeafNode::DoSchedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items)
{
    if (m_children.empty()) {
        return false;
    }

    if (m_policy == Policy::RR) {
        uint32_t startIdx = m_rrIndex;
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            uint32_t current = (startIdx + i) % m_children.size();
            
            Ptr<VirtualOutputQueue> voq = m_children[current];
            bool ok = voq->Evict(size, num, items);
            if (ok) {
                m_rrIndex = (current + 1) % m_children.size();
                return true;
            }
        }
    } else if (m_policy == Policy::SP) {
        for (uint32_t i = 0; i < m_children.size(); ++i) {
            Ptr<VirtualOutputQueue> voq = m_children[i];
            bool ok = voq->Evict(size, num, items);
            if (ok) {
                return true;
            }
        }
    } else {
        return false;
    }

    return false;
}

}