#include "memory-system.h"
#include "callback.h"
#include "log-macros-enabled.h"
#include "log.h"
#include "nstime.h"
#include "object.h"
#include "simulator.h"

#include "base/request.h"
#include "ramulator/src/base/config.h"
#include "uinteger.h"

#include "ns3/log.h"
#include <cstdint>
#include <string>
#include <vector>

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
            .AddAttribute(
                "DramSize",
                "The total capacity of dram",
                UintegerValue(static_cast<uint64_t>(2L << 30)), // 2G
                MakeUintegerAccessor(&MemorySystem::GetDramMaxSize, &MemorySystem::SetDramMaxSize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "DramAtomicOpsize",
                "Atomic Operating Size of dram",
                UintegerValue(static_cast<uint64_t>(1L << 5)), // 32B
                MakeUintegerAccessor(&MemorySystem::SetDramAtomicOpsize, &MemorySystem::GetDramAtomicOpsize),
                MakeUintegerChecker<uint64_t>())
    ;
    return tid;
}

MemorySystem::~MemorySystem() 
{
    NS_LOG_FUNCTION(this);
}

MemorySystem::MemorySystem()
{
    NS_LOG_FUNCTION(this);
}

void
MemorySystem::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    YAML::Node config = Ramulator::Config::parse_config_file(m_config, {});
    
    m_memorySystem = Ramulator::Factory::create_memory_system(config);
    m_frontEnd = Ramulator::Factory::create_frontend(config);

    m_memorySystem->connect_frontend(m_frontEnd);
    m_frontEnd->connect_memory_system(m_memorySystem);

    m_memorySystem->set_wakeup_callback([&](int controllerId) {
        sendRequestDone(controllerId);
    });

    Object::DoInitialize();
}

void
MemorySystem::DoDispose()
{
    NS_LOG_FUNCTION(this);
    delete m_memorySystem;
    delete m_frontEnd;
    Object::DoDispose();
}

void
MemorySystem::SetConfig(const std::string& config_path) 
{
    NS_LOG_FUNCTION(this << config_path);
    m_config = config_path;
}

const std::string&
MemorySystem::GetConfig() const
{
    NS_LOG_FUNCTION(this);
    return m_config;
}

bool
MemorySystem::Send(Ptr<MemorySystem::BatchReq> batch)
{
    NS_LOG_FUNCTION(this);
    std::vector<Ramulator::Request> batch_req;
    
    // make ramulator batch
    uint64_t opsize = batch->m_batchSize / m_dramAtomicOpSize;
    for (int i = 0; i < opsize; i++) {
        uint64_t addr = batch->m_baseAddr + i * m_dramAtomicOpSize;
        batch_req.emplace_back(addr, batch->m_type, batch->m_batchId, [&](Ramulator::Request& req){
            Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                &m_reqDoneCallback,
                this,
                req.source_id,
                req.type_id
            );
        });
    }

    return m_memorySystem->send_batch(batch_req);
}

void
MemorySystem::SetReqSendCallback(Callback<void, int> reqSendCallback)
{
    NS_LOG_FUNCTION(this);
    m_reqSendCallback = reqSendCallback;
}

void
MemorySystem::SetReqDoneCallback(Callback<void, int, ReqType> reqDoneCallback)
{
    NS_LOG_FUNCTION(this);
    m_reqDoneCallback = reqDoneCallback;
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
MemorySystem::GetClockRatio() const
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_clock_ratio();
}

float
MemorySystem::GetTCK() const
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_tCK();
}

uint64_t
MemorySystem::GetNCK() const
{
    NS_LOG_FUNCTION(this);

    return m_memorySystem->get_clk();
}

Time
MemorySystem::GetCurrentTime() const
{
    NS_LOG_FUNCTION(this);

    return TimeStep((uint64_t)(((double)m_memorySystem->get_clk()) * m_memorySystem->get_tCK()));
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

void
MemorySystem::SetDramMaxSize(uint64_t size)
{
    NS_LOG_FUNCTION(this);
    m_dramSize = size;
}

uint64_t
MemorySystem::GetDramMaxSize() const
{
    NS_LOG_FUNCTION(this);
    return m_dramSize;
}

void
MemorySystem::SetDramAtomicOpsize(uint64_t size)
{
    NS_LOG_FUNCTION(this);
    m_dramAtomicOpSize = size;
}

uint64_t
MemorySystem::GetDramAtomicOpsize() const
{
    NS_LOG_FUNCTION(this);
    return m_dramAtomicOpSize;
}

void
MemorySystem::sendRequestDone(int controllerId)
{
    NS_LOG_FUNCTION(this);
    
    if (m_reqSendCallback) {
        Simulator::ScheduleNow(&MemorySystem::m_reqSendCallback, this);
    }
}

}
