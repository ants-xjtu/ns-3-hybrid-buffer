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

#include "ns3/log.h"
#include "ns3/uinteger.h"
#include "ns3/string.h"

#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace
{

bool
HbStallTraceEnabled()
{
    const char* value = std::getenv("HB_STALL_TRACE");
    return value && value[0] != '\0' && !(value[0] == '0' && value[1] == '\0');
}

bool
HbStallTraceNow()
{
    if (!HbStallTraceEnabled())
    {
        return false;
    }

    static const int64_t afterNs = []() {
        const char* value = std::getenv("HB_STALL_TRACE_AFTER_NS");
        return value ? std::strtoll(value, nullptr, 10) : 0;
    }();

    return ns3::Simulator::Now().GetNanoSeconds() >= afterNs;
}

} // namespace

namespace ns3
{

/* ... */
NS_LOG_COMPONENT_DEFINE("MemorySystem");

NS_OBJECT_ENSURE_REGISTERED(TxnQueue);
NS_OBJECT_ENSURE_REGISTERED(TxnQueueInterface);
NS_OBJECT_ENSURE_REGISTERED(MemorySystem);

DramRequest::DramRequest()
    : m_type(READ),
    m_bufferId(0),
    m_channelId(0),
    m_batchSize(0),
    m_baseAddr(0),
    m_rank(0),
    m_enqueueSequence(0),
    m_lastChunck(false)
{
    NS_LOG_FUNCTION(this);
}

DramRequest::~DramRequest()
{
    NS_LOG_FUNCTION(this);
}

void 
DramRequest::SetType(Type type)
{
    NS_LOG_FUNCTION(this);
    m_type = type;
}

DramRequest::Type 
DramRequest::GetType() const
{
    NS_LOG_FUNCTION(this);
    return m_type;
}

void 
DramRequest::SetBufferId(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_bufferId = id;
}

uint32_t 
DramRequest::GetBufferId() const
{
    NS_LOG_FUNCTION(this);
    return m_bufferId;
}

void 
DramRequest::SetChannelId(uint32_t id)
{
    NS_LOG_FUNCTION(this);
    m_channelId = id;
}

uint32_t 
DramRequest::GetChannelId() const
{
    NS_LOG_FUNCTION(this);
    return m_channelId;
}
    
void 
DramRequest::SetSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_batchSize = size;
}

uint32_t 
DramRequest::GetSize() const
{
    NS_LOG_FUNCTION(this);
    return m_batchSize;
}

void 
DramRequest::SetBaseAddr(uint64_t addr)
{
    NS_LOG_FUNCTION(this);
    m_baseAddr = addr;
}
    
uint64_t 
DramRequest::GetBaseAddr() const
{
    NS_LOG_FUNCTION(this);
    return m_baseAddr;
}

void 
DramRequest::SetRank(uint64_t rank)
{
    NS_LOG_FUNCTION(this);
    m_rank = rank;
}

uint64_t 
DramRequest::GetRank() const
{
    NS_LOG_FUNCTION(this);
    return m_rank;
}

void
DramRequest::SetEnqueueSequence(uint64_t sequence)
{
    NS_LOG_FUNCTION(this);
    m_enqueueSequence = sequence;
}

uint64_t
DramRequest::GetEnqueueSequence() const
{
    NS_LOG_FUNCTION(this);
    return m_enqueueSequence;
}

void 
DramRequest::MarkLastChunck()
{
    NS_LOG_FUNCTION(this);
    m_lastChunck = true;
}

bool 
DramRequest::IsLastChucnk() const
{
    NS_LOG_FUNCTION(this);
    return m_lastChunck;
}

TypeId
TxnQueue::GetTypeId()
{  
    static TypeId tid = 
        TypeId("ns3::TxnQueue")
            .SetParent<Object>()
            .AddConstructor<TxnQueue>()
            .SetGroupName("Core")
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
            .AddConstructor<TxnQueueInterface>()
            .SetGroupName("Core")
            .AddAttribute(
                "TxnQueueNum",
                "Number of txn queues",
                UintegerValue(MemorySystem::DEFAULT_CHANNEL_NUM), // 8 channels
                MakeUintegerAccessor(&TxnQueueInterface::SetNTxnQueues, &TxnQueueInterface::GetNTxnQueues),
                MakeUintegerChecker<uint64_t>())
    ;
    return tid;
}

TxnQueueInterface::TxnQueueInterface()
{
    NS_LOG_FUNCTION(this);
}

TxnQueueInterface::~TxnQueueInterface()
{
    NS_LOG_FUNCTION(this);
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
    return queue;
}

TypeId
MemorySystem::GetTypeId()
{  
    static TypeId tid = 
        TypeId("ns3::MemorySystem")
            .SetParent<Object>()
            .SetGroupName("Core")
            .AddConstructor<MemorySystem>()
            .AddAttribute(
                "DramAtomicOpsize",
                "Atomic Operating Size of dram",
                UintegerValue(MemorySystem::DEFAULT_DRAM_ATOMIC_OPSIZE), // 32B
                MakeUintegerAccessor(&MemorySystem::SetDramAtomicOpsize, &MemorySystem::GetDramAtomicOpsize),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "DramConfigPath",
                "Dram Config File Path",
                StringValue(MemorySystem::DEFAULT_DRAM_CONFIG_PATH), // 32B
                MakeStringAccessor(&MemorySystem::SetConfig, &MemorySystem::GetConfig),
                MakeStringChecker())
            .AddAttribute(
                "DramChannelNum",
                "Number of dram channels",
                UintegerValue(MemorySystem::DEFAULT_CHANNEL_NUM), // 8
                MakeUintegerAccessor(&MemorySystem::SetNDramChannel, &MemorySystem::GetNDramChannel),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "ClockPeriod",
                "Time of dram clock period",
                TimeValue(NanoSeconds(1)), // default 1ns
                MakeTimeAccessor(&MemorySystem::SetClockPeriod, &MemorySystem::GetClockPeriod),
                MakeTimeChecker())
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

    NS_ASSERT_MSG(m_txnQueueInterface, "MemorySystem::DoInitialize: txnQueueInterface not set");
    m_txnQueueInterface->Initialize();

    m_memorySystem = Ramulator::Factory::create_memory_system(config);
    m_frontEnd = Ramulator::Factory::create_frontend(config);

    m_memorySystem->connect_frontend(m_frontEnd);
    m_frontEnd->connect_memory_system(m_memorySystem);

    m_memorySystem->set_req_enqueue_callback([&](int channelId){
        Ptr<TxnQueue> txnQueue = m_txnQueueInterface->GetTxnQueue(channelId);
        txnQueue->NotifyReqEnqueue();
    });

    m_memorySystem->set_req_dequeue_callback([&](int channelId){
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
MemorySystem::Send(Ptr<DramRequest> req)
{
    NS_LOG_FUNCTION(this);
    std::vector<Ramulator::Request> batchReq;
    // std::cout << "send req" << std::endl;
    // check txn queue capacity
    Ptr<TxnQueueInterface> txnQueueInterface = GetTxnQueueInterface();
    NS_ASSERT_MSG(txnQueueInterface, "MemorySystem::Send: txnQueueInterface not set");
    
    Ptr<TxnQueue> queue = m_txnQueueInterface->GetTxnQueue(req->GetChannelId());
    NS_ASSERT_MSG(queue, "MemorySystem::Send: txnQueue not set");
    if ((queue->GetMaxQueueSize() - queue->GetCurrentQueueSize()) < m_batchSize) {
        if (HbStallTraceNow() && req->GetType() == DramRequest::READ)
        {
            std::cout << "[HB_STALL] memory-send-read-failed"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " mem_time_ns=" << GetCurrentTime().GetNanoSeconds()
                      << " bundle=" << req->GetBufferId()
                      << " channel=" << req->GetChannelId()
                      << " size=" << req->GetSize()
                      << " queue_current=" << queue->GetCurrentQueueSize()
                      << " queue_max=" << queue->GetMaxQueueSize()
                      << " batch_size=" << m_batchSize
                      << std::endl;
        }
        // can not send
        // std::cout << "txn queue is full" << std::endl;
        return false;    
    }

    uint64_t opsize = (req->GetSize() + m_dramAtomicOpSize - 1) / m_dramAtomicOpSize;
    batchReq.clear();
    for (uint64_t i = 0; i < opsize; i++) {
        uint64_t addr = req->GetBaseAddr() + i * m_dramAtomicOpSize;
        batchReq.emplace_back(addr, req->GetType(), req->GetBufferId(), [&](Ramulator::Request& req){
            // std::cout << "req callback at " << GetCurrentTime() << ", " << Simulator::Now() << std::endl;
            Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                &MemorySystem::RequestFinished,
                this,
                req
            );
        });
    }

    // std::cout << "batch size: " << batch_req.size() << ", channel: " << i << std::endl;
    bool ok = m_memorySystem->send_batch(batchReq, req->GetChannelId());
    NS_ASSERT_MSG(ok, "MemorySystem::Send: send batch failed");
    if (HbStallTraceNow() && req->GetType() == DramRequest::READ)
    {
        std::cout << "[HB_STALL] memory-send-read"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " mem_time_ns=" << GetCurrentTime().GetNanoSeconds()
                  << " bundle=" << req->GetBufferId()
                  << " channel=" << req->GetChannelId()
                  << " size=" << req->GetSize()
                  << " atomic_ops=" << opsize
                  << std::endl;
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

void
MemorySystem::SetClockPeriod(Time period)
{
    NS_LOG_FUNCTION(this);
    m_clockPeriod = period;
}

Time
MemorySystem::GetClockPeriod() const
{   
    NS_LOG_FUNCTION(this);
    return m_clockPeriod;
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
    return m_clockPeriod * GetNCK();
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

    // try to send next batch
    if (!m_reqSendCallback.IsNull()) {
        m_reqSendCallback();
    }
}

void
MemorySystem::RequestFinished(Ramulator::Request req)
{
    NS_LOG_FUNCTION(this);

    FinishedRequest finishedReq;
    finishedReq.bufferId = req.source_id;
    finishedReq.reqForward = req.forward;
    finishedReq.size = GetDramAtomicOpsize();
    finishedReq.startTime = (req.arrive + 1) * GetClockPeriod();
    finishedReq.finishTime = req.depart * GetClockPeriod();
    
    if (req.type_id == 0) {
        // read
        finishedReq.type = DramRequest::READ;
        if (HbStallTraceNow())
        {
            static uint64_t readDonePrints = 0;
            if (readDonePrints < 1000000)
            {
                ++readDonePrints;
                std::cout << "[HB_STALL] memory-read-finished"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds()
                          << " mem_time_ns=" << GetCurrentTime().GetNanoSeconds()
                          << " bundle=" << finishedReq.bufferId
                          << " size=" << finishedReq.size
                          << " forward=" << finishedReq.reqForward
                          << " req_start_ns=" << finishedReq.startTime.GetNanoSeconds()
                          << " req_finish_ns=" << finishedReq.finishTime.GetNanoSeconds()
                          << std::endl;
            }
        }
        m_reqDoneCallback(finishedReq);
    } else if (req.type_id == 1) {
        // write
        finishedReq.type = DramRequest::WRITE;
        m_reqDoneCallback(finishedReq);
    } else {
        NS_ASSERT_MSG(false, "MemorySystem: Unknown request type");
    }
}

void 
MemorySystem::SetTxnQueueInterface(Ptr<TxnQueueInterface> txnQueueInterface)
{
    NS_LOG_FUNCTION(this);
    m_txnQueueInterface = txnQueueInterface;
}

Ptr<TxnQueueInterface> 
MemorySystem::GetTxnQueueInterface() const
{
    NS_LOG_FUNCTION(this);
    return m_txnQueueInterface;
}

void 
MemorySystem::SetDramBatchSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_batchSize = size;
}

uint32_t 
MemorySystem::GetDramBatchSize() const
{
    NS_LOG_FUNCTION(this);
    return m_batchSize;
}

void 
MemorySystem::SetNDramChannel(uint32_t nDramChannel)
{
    NS_LOG_FUNCTION(this);
    m_nDramChannel = nDramChannel;
}

uint32_t
MemorySystem::GetNDramChannel() const
{
    NS_LOG_FUNCTION(this);
    return m_nDramChannel;
}

}
