#include "credit-scheduler.h"
#include "virtual-output-queue.h"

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
            bool ok = voq->Dequeue(credit, items);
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
            bool ok = voq->Dequeue(credit, items);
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