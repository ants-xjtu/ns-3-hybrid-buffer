#include "eviction-control.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("EvictionControl");

NS_OBJECT_ENSURE_REGISTERED(EvictionControl);

TypeId
EvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::EvictionControl")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
    ;

    return tid;
}

void
EvictionControl::CheckEviction()
{
    NS_LOG_FUNCTION(this);
    bool ok = DoCheckEviction();
    if (ok) {
        if (!m_evict.IsNull()) {
            m_evict();
        }
    }
}

void 
EvictionControl::SetEvictCallback(EvictCallback func)
{
    NS_LOG_FUNCTION(this);
    m_evict = func;
}

} // namespace ns3