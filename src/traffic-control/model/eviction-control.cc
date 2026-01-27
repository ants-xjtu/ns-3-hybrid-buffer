#include "eviction-control.h"
#include "switch-mmu.h"
#include <cstdint>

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

bool
EvictionControl::CheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);
    return DoCheckEviction(packetEvicted);
}

void
EvictionControl::SetProtectedMap(std::map<QID, bool>& map)
{
    NS_LOG_FUNCTION(this);
    m_protectedMap = map;
}

} // namespace ns3