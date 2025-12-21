#include "memory-system.h"

#include "ramulator/src/base/config.h"

#include "ns3/log.h"

namespace ns3
{

/* ... */
NS_LOG_COMPONENT_DEFINE("MemorySystem");

NS_OBJECT_ENSURE_REGISTERED(MemorySystem);

TypeId
MemorySystem::GetTypeId()
{  
    static TypeId tid = 
        TypeId("ns3::MemorySystem")
            .SetParent<Object>()
            .SetGroupName("MemorySystem")
            .AddConstructor<MemorySystem>()
    ;
    return tid;
}

MemorySystem::~MemorySystem() 
{
    NS_LOG_FUNCTION(this);

    m_memorySystem = nullptr;
}

MemorySystem::MemorySystem()
    : m_memorySystem(nullptr)
{
    NS_LOG_FUNCTION(this);
}

void
MemorySystem::Setup(const std::string& config_path) {
    if (m_memorySystem != nullptr) 
    {
        NS_FATAL_ERROR("Memory system has already been initialized!");
    }

    YAML::Node config = Ramulator::Config::parse_config_file(config_path, {});
    
    m_memorySystem = Ramulator::Factory::create_memory_system(config);
    m_frontEnd = Ramulator::Factory::create_frontend(config);

    m_memorySystem->connect_frontend(m_frontEnd);
    m_frontEnd->connect_memory_system(m_memorySystem);
}

void 
MemorySystem::Send(int req_type_id, uint64_t addr, int source_id, std::function<void(Ramulator::Request&)> callback)
{
    //NS_LOG_FUNCTION(this << req_type_id << addr << source_id << callback);

    m_frontEnd->receive_external_requests(req_type_id, addr, source_id, callback);
}

void 
MemorySystem::Tick() 
{
    NS_LOG_FUNCTION(this);

    m_memorySystem->tick();
}

void 
MemorySystem::Finalize()
{
    NS_LOG_FUNCTION(this);

    m_memorySystem->finalize();
}

int
MemorySystem::GetClockRatio()
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_clock_ratio();
}

float
MemorySystem::GetTCK()
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_tCK();
}

uint64_t
MemorySystem::GetNCK()
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_clk();
}

uint64_t
MemorySystem::GetCurrentTime()
{
    NS_LOG_FUNCTION(this);

    return (uint64_t)(((double)m_memorySystem->get_clk()) * m_memorySystem->get_tCK());
}

std::vector<size_t>
MemorySystem::GetRowReadMissTimes() const { 
    NS_LOG_FUNCTION(this);
        
    return m_memorySystem->get_row_read_miss_times();
}

std::vector<size_t> 
MemorySystem::GetRowReadAccessTimes() const {
    NS_LOG_FUNCTION(this);
        
    return m_memorySystem->get_row_read_access_times();
}

std::vector<size_t> 
MemorySystem::GetRowWriteMissTimes() const {
    NS_LOG_FUNCTION(this);
        
    return m_memorySystem->get_row_write_miss_times();
}

std::vector<size_t> 
MemorySystem::GetRowWriteAccessTimes() const {
    NS_LOG_FUNCTION(this);
        
    return m_memorySystem->get_row_write_access_times();
}

}
