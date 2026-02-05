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
    m_enableWBufferThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enablePortThroughputTracing = false;

    m_enableSramBufferUsageTracing = false;
    m_enableWriteBufferUsageTracing = false;
    m_enableDramBufferUsageTracing = false;
    m_enableGlobalStatsTracing = false;
    m_enableVOQUsageTracing = false;
    m_enablePacketArrivalTracing = false;
    m_enablePacketReadLatencyTracing = false;
}

MultiNodeBase::~MultiNodeBase()
{
    NS_LOG_FUNCTION(this);
}

void
MultiNodeBase::SetupSimulator() 
{
    NS_LOG_FUNCTION(this);

    m_multiNodeSim = m_simulatorFactory.Create<MultiNodeSimulatorImpl>();

    Simulator::SetImplementation(m_multiNodeSim);
}

void 
MultiNodeBase::EnableHbmThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableHbmThroughputTracing = true;
    m_hbmThroughputMeasureWindow = measureWindow;
}

void 
MultiNodeBase::EnableWBufferThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableWBufferThroughputTracing = true;
    m_wbufferThroughputMeasureWindow = measureWindow;
}

void 
MultiNodeBase::EnableSramThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableSramThroughputTracing = true;
    m_sramThroughputMeasureWindow = measureWindow;
}

void 
MultiNodeBase::EnableSramBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableSramBufferUsageTracing = true;
}

void 
MultiNodeBase::EnableDramBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableDramBufferUsageTracing = true;
}

void 
MultiNodeBase::EnableWriteBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableWriteBufferUsageTracing = true;
}

void 
MultiNodeBase::EnableVOQUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableVOQUsageTracing = true;
}

void
MultiNodeBase::EnableGlobalStatsTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableGlobalStatsTracing = true;
}

void 
MultiNodeBase::EnablePortThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enablePortThroughputTracing = true;
    m_portThroughputMeasureWindow = measureWindow;
}

void
MultiNodeBase::EnablePacketArrivalTracing()
{
    NS_LOG_FUNCTION(this);
    m_enablePacketArrivalTracing = true;
}

void
MultiNodeBase::EnablePacketReadLatencyTracing()
{
    NS_LOG_FUNCTION(this);
    m_enablePacketReadLatencyTracing = true;
}

} // namespace hb

} // namespace ns3
