#include "memory-system.h"
#include "assert.h"
#include "callback.h"
#include "log-macros-enabled.h"
#include "log.h"
#include "nstime.h"
#include "object-factory.h"
#include "object.h"
#include "ptr.h"
#include "simulator.h"

#include "base/request.h"
#include "ramulator/src/base/config.h"
#include "string.h"
#include "uinteger.h"

#include "ns3/log.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

/* ... */
NS_LOG_COMPONENT_DEFINE("MemorySystem");

NS_OBJECT_ENSURE_REGISTERED(MemorySystem);

TypeId
TxnQueue::GetTypeId()
{  
    static TypeId tid = 
        TypeId("ns3::TxnQueue")
            .SetParent<Object>()
            .AddConstructor<TxnQueue>()
            .SetGroupName("TxnQueue")
            .AddAttribute(
                "MaxSize",
                "Max Queue Size",
                UintegerValue(MemorySystem::DEFAULT_MAX_TXN_QUEUE_SIZE), // 32B
                MakeUintegerAccessor(&TxnQueue::SetMaxQueueSize, &TxnQueue::GetMaxQueueSize),
                MakeUintegerChecker<uint64_t>())
    ;
    return tid;
}

TxnQueue::TxnQueue()
    : m_currentQueueSize(0)
{
    NS_LOG_FUNCTION(this);
}

TxnQueue::~TxnQueue()
{
    NS_LOG_FUNCTION(this);
}

void
TxnQueue::SetMaxQueueSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_maxQueueSize = size;
}

uint32_t
TxnQueue::GetMaxQueueSize() const
{
    NS_LOG_FUNCTION(this);
    return m_maxQueueSize;
}

uint32_t
TxnQueue::GetCurrentQueueSize() const
{
    NS_LOG_FUNCTION(this);
    return m_currentQueueSize;
}

void
TxnQueue::NotifyReqEnqueue()
{
    NS_LOG_FUNCTION(this);
    ReqEnqueued();
}

void
TxnQueue::NotifyReqDequeue()
{
    NS_LOG_FUNCTION(this);
    ReqDequeued();
}

void
TxnQueue::ReqEnqueued()
{
    NS_LOG_FUNCTION(this);
    m_currentQueueSize += 1;
}

void
TxnQueue::ReqDequeued()
{
    NS_LOG_FUNCTION(this);
    m_currentQueueSize -= 1;
}

TypeId
TxnQueueInterface::GetTypeId()
{  
    static TypeId tid = 
        TypeId("ns3::TxnQueueInterface")
            .SetParent<Object>()
            .SetGroupName("TxnQueueInterface")
            .AddAttribute(
                "TxnQueueNum",
                "Number of txn queues",
                UintegerValue(MemorySystem::DEFAULT_CHANNEL_NUM), // 32B
                MakeUintegerAccessor(&TxnQueueInterface::SetNTxnQueues, &TxnQueueInterface::GetNTxnQueues),
                MakeUintegerChecker<uint64_t>(1, MemorySystem::DEFAULT_CHANNEL_NUM))
    ;
    return tid;
}

void
TxnQueueInterface::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    if (m_txnQueues.empty() || m_txnQueues.size() != m_nTxnQueues) {
        m_txnQueues.resize(m_nTxnQueues);
    }

    for (uint32_t i = 0; i < m_nTxnQueues; i++) {
        if (GetTxnQueue(i) == nullptr) {
            Ptr<TxnQueue> queue = CreateObjectWithAttributes<TxnQueue>(
                "MaxSize", UintegerValue(MemorySystem::DEFAULT_MAX_TXN_QUEUE_SIZE)
            );
            NS_ASSERT_MSG(queue, "TxnQueueInterface::DoInitialize: failed to create txn queue");
            SetTxnQueue(queue, i);
        }
    }
}

void
TxnQueueInterface::SetNTxnQueues(uint32_t nTxnQueues)
{
    NS_LOG_FUNCTION(this);
    m_nTxnQueues = nTxnQueues;
}

uint32_t
TxnQueueInterface::GetNTxnQueues() const
{
    NS_LOG_FUNCTION(this);
    return m_nTxnQueues;
}

void
TxnQueueInterface::SetTxnQueue(Ptr<TxnQueue> queue, std::size_t i)
{
    NS_LOG_FUNCTION(this);
    m_txnQueues[i] = queue;
}

Ptr<TxnQueue>
TxnQueueInterface::GetTxnQueue(std::size_t i) const
{
    NS_ASSERT_MSG(i < m_nTxnQueues, "TxnQueueInterface::GetTxnQueue: index overflow");
    Ptr<TxnQueue> queue = m_txnQueues[i];
    NS_ASSERT_MSG(queue, "TxnQueueInterface::GetTxnQueue: cannot get txn queue");
    return queue;
}

MemorySystem::BatchReq::BatchReq()
    : m_batchId(0),
    m_type(READ),
    m_baseAddr(0),
    m_batchSize(0)
{
    NS_LOG_FUNCTION(this);
}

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

    m_memorySystem->set_req_enqueue_callback([&](int channelId){
        Ptr<TxnQueue> txnQueue = m_txnQueueInterface->GetTxnQueue(channelId);
        txnQueue->NotifyReqEnqueue();
    });

    m_memorySystem->set_req_enqueue_callback([&](int channelId){
        Ptr<TxnQueue> txnQueue = m_txnQueueInterface->GetTxnQueue(channelId);
        txnQueue->NotifyReqDequeue();

        if ((txnQueue->GetMaxQueueSize() - txnQueue->GetCurrentQueueSize()) >= m_batchSize) {
            TryWakeup();
        }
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
MemorySystem::Send(BatchReq& batch)
{
    NS_LOG_FUNCTION(this);
    std::vector<Ramulator::Request> batch_req;
    
    // check txn queue capacity
    uint32_t nTxnQueues = m_txnQueueInterface->GetNTxnQueues();
    for (uint32_t i = 0; i < nTxnQueues; i++) {
        Ptr<TxnQueue> queue = m_txnQueueInterface->GetTxnQueue(i);
        if ((queue->GetMaxQueueSize() - queue->GetCurrentQueueSize()) < m_batchSize) {
            // can not send
            return false;    
        }
    }

    uint64_t subBatchSize = batch.m_batchSize / m_nDramChannel;
    uint64_t opsize = subBatchSize / m_dramAtomicOpSize;
    uint64_t baseAddr = batch.m_baseAddr / m_nDramChannel; // partitioned into all channels
    // make ramulator batch
    for (uint32_t i = 0; i < m_nDramChannel; i++) {
        for (uint64_t i = 0; i < opsize; i++) {
            uint64_t addr = baseAddr + i * m_dramAtomicOpSize;
            batch_req.emplace_back(addr, batch.m_type, batch.m_batchId, [&](Ramulator::Request& req){
                // std::cout << "req callback at " << GetCurrentTime() << ", " << Simulator::Now() << std::endl;
                Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                    &MemorySystem::RequestFinished,
                    this,
                    req
                );
            });
        }

        bool ok = m_memorySystem->send_batch(batch_req, i);
        NS_ASSERT_MSG(ok, "MemorySystem::Send: send batch failed");
    }

    return true;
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
MemorySystem::TryWakeup()
{
    NS_LOG_FUNCTION(this);

    for (std::size_t i = 0; i < m_txnQueueInterface->GetNTxnQueues(); i++) {
        Ptr<TxnQueue> txnQueue = m_txnQueueInterface->GetTxnQueue(i);
        if ((txnQueue->GetMaxQueueSize() - txnQueue->GetCurrentQueueSize()) < m_batchSize) {
            return;
        }
    }

    // try to send next batch
    if (!m_reqSendCallback.IsNull()) {
        m_reqSendCallback();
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
