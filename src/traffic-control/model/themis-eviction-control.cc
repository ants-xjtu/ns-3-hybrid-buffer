#include "themis-eviction-control.h"

#include "traffic-manager.h"

#include "ns3/log.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("ThemisEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(ThemisEvictionControl);

TypeId
ThemisEvictionControl::GetTypeId()
{
    static TypeId tid = TypeId("ns3::ThemisEvictionControl")
                            .SetParent<EvictionControl>()
                            .SetGroupName("TrafficControl")
                            .AddConstructor<ThemisEvictionControl>();
    return tid;
}

ThemisEvictionControl::ThemisEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

ThemisEvictionControl::~ThemisEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

bool
ThemisEvictionControl::DoCheckEviction()
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficManager> tm = GetObject<TrafficManager>();
    NS_ASSERT_MSG(tm, "ThemisEvictionControl::DoCheckEviction: traffic manager not set");

    return tm->ShouldStartThemisMigration();
}

} // namespace ns3
