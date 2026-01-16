#include "memory-system.h"
#include "assert.h"
#include "callback.h"
#include "log-macros-enabled.h"
#include "log.h"
#include "nstime.h"
#include "object.h"
#include "simulator.h"

#include "base/request.h"
#include "ramulator/src/base/config.h"
#include "string.h"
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
                "DramAtomicOpsize",
                "Atomic Operating Size of dram",
                UintegerValue(DEFAULT_DRAM_ATOMIC_OPSIZE), // 32B
                MakeUintegerAccessor(&MemorySystem::SetDramAtomicOpsize, &MemorySystem::GetDramAtomicOpsize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "DramConfigPath",
                "Dram Config File Path",
                StringValue(DEFAULT_DRAM_CONFIG_PATH), // 32B
                MakeStringAccessor(&MemorySystem::SetConfig, &MemorySystem::GetConfig),
                MakeStringChecker())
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
MemorySystem::Send(BatchReq& batch, uint32_t channelId)
{
    NS_LOG_FUNCTION(this);
    std::vector<Ramulator::Request> batch_req;
    
    // make ramulator batch
    uint64_t opsize = batch.m_batchSize / m_dramAtomicOpSize;
    for (uint64_t i = 0; i < opsize; i++) {
        uint64_t addr = batch.m_baseAddr + i * m_dramAtomicOpSize;
        batch_req.emplace_back(addr, batch.m_type, batch.m_batchId, [&](Ramulator::Request& req){
            // std::cout << "req callback at " << GetCurrentTime() << ", " << Simulator::Now() << std::endl;
            Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                &MemorySystem::RequestFinished,
                this,
                req
            );
        });
    }

    return m_memorySystem->send_batch(batch_req, static_cast<int>(channelId));
}

void
MemorySystem::SetReqSendCallback(ReqSendCallback reqSendCallback)
{
    NS_LOG_FUNCTION(this);
    m_reqSendCallback = reqSendCallback;
}

void
MemorySystem::SetReqDoneCallback(ReqDoneCallback reqDoneCallback)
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

    if (!m_reqSendCallback.IsNull()) {
        // wake upper layer to send next batch
        m_reqSendCallback(controllerId);
    }
}

void
MemorySystem::RequestFinished(Ramulator::Request req)
{
    NS_LOG_FUNCTION(this);
    if (req.type_id == 0) {
        // read
        m_reqDoneCallback(req.source_id, ReqType::READ, req.forward, req.depart, req.arrive);
    } else if (req.type_id == 1) {
        // write
        m_reqDoneCallback(req.source_id, ReqType::WRITE, req.forward, req.depart, req.arrive);
    } else {
        NS_ASSERT_MSG(false, "MemorySystem: Unknown request type");
    }
}

}
