#include "buffer-pool.h"

#include "ns3/log.h"

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("BufferPool");

NS_OBJECT_ENSURE_REGISTERED(BufferPool);

TypeId
BufferPool::GetTypeId() 
{
    static TypeId tid =
        TypeId("ns3::BufferPool")
            .SetParent<Object>()
            .SetGroupName("network")
    ;

    return tid;
}

BufferPool::~BufferPool() 
{
    NS_LOG_FUNCTION(this);
}
} //namespace ns3
