#include "multi-node-base.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("MultiNodeBase");

MultiNodeBase::MultiNodeBase(std::string simName, Time start, Time stop)
    : SimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_simulatorFactory.SetTypeId("ns3::MultiNodeSimulatorImpl");

    m_enableHbmThroughputTracing = false;
    m_enableWCacheThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enableBufferUsageTracing = false;
    m_enableQueueUsageTracing = false;
    m_enableBmResultTracing = false;
    m_enablePortThroughputTracing = false;
    m_enableQueueThroughputTracing = false;
    m_enableSqThroughputTracing = false;
    m_enableQueueWCacheTracing = false;
    m_enableQueueSramTracing = false;
    m_enableQueueHbmTracing = false;
    m_hbmThroughputMeasureWindow = MilliSeconds(1);
}

MultiNodeBase::~MultiNodeBase()
{
    NS_LOG_FUNCTION(this);
}

void
MultiNodeBase::SetupConfig(const std::string& configPath) 
{
    NS_LOG_FUNCTION(this);

    m_configPath = configPath;
}

void
MultiNodeBase::SetupSimulator() 
{
    NS_LOG_FUNCTION(this);

    m_multi_node_sim = m_simulatorFactory.Create<MultiNodeSimulatorImpl>();

    Simulator::SetImplementation(m_multi_node_sim);
}

} // namespace hb

} // namespace ns3
