#include "eviction-control.h"
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("EvictionControl");

NS_OBJECT_ENSURE_REGISTERED(EvictionControl);

TypeId
EvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::AdmissionControl")
            .SetParent<Object>()
            .SetGroupName("network")
            .AddConstructor<EvictionControl>()
    ;

    return tid;
}

void
EvictionControl::SetEvictionCallback(EvictionCallback func)
{
    NS_LOG_FUNCTION(this);
    m_EvictCallback = func;
}

void
EvictionControl::CheckEviction(std::vector<uint64_t> &evictSet)
{
    NS_LOG_FUNCTION(this);

    DoCheckEviction(evictSet);
    m_EvictCallback(evictSet);
}


} // namespace ns3