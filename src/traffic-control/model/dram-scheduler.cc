#include "dram-scheduler.h"

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"
#include "ns3/string.h"
#include "ns3/callback.h"

#include <cstdlib>
#include <cstdint>
#include <iostream>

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

namespace ns3 {

NS_LOG_COMPONENT_DEFINE("DramRequestScheduler");

NS_OBJECT_ENSURE_REGISTERED(DramRequestScheduler);

DramRequestScheduler::Stats::Stats()
    : nTotalReceivedWriteBytes(0),
    nTotalReceivedWritePackets(0),
    nTotalReceivedReadBytes(0),
    nTotalReceivedReadPackets(0),
    nTotalIssuedWriteBytes(0),
    nTotalIssuedWritePackets(0),
    nTotalCanceledWriteBytes(0),
    nTotalCanceledWritePackets(0),
    nTotalIssuedReadBytes(0),
    nTotalIssuedReadPackets(0),
    nTotalForwardReadBytes(0),
    nTotalForwardReadPackets(0)
{
    NS_LOG_FUNCTION(this);
}

uint64_t 
DramRequestScheduler::GetNTotalReceivedWriteBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalReceivedWriteBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalReceivedWritePackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalReceivedWritePackets;
}

uint64_t 
DramRequestScheduler::GetNTotalReceivedReadBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalReceivedReadBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalReceivedReadPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalReceivedReadPackets;
}

uint64_t 
DramRequestScheduler::GetNTotalIssuedWriteBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalIssuedWriteBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalIssuedWritePackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalIssuedWritePackets;
}

uint64_t 
DramRequestScheduler::GetNTotalCanceledWriteBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalCanceledWriteBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalCanceledWritePackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalCanceledWritePackets;
}

uint64_t 
DramRequestScheduler::GetNTotalIssuedReadBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalIssuedReadBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalIssuedReadPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalIssuedReadPackets;
}

uint64_t 
DramRequestScheduler::GetNTotalForwardReadBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalForwardReadBytes;
}

uint64_t 
DramRequestScheduler::GetNTotalForwardReadPackets() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.nTotalForwardReadPackets;
}

DramRequestScheduler::DramRequestScheduler()
    : m_needWake(false),
    m_virtualTime(0),
    m_nextEnqueueSequence(0)
{
    NS_LOG_FUNCTION(this);
}

DramRequestScheduler::~DramRequestScheduler()
{
    NS_LOG_FUNCTION(this);
}

TypeId
DramRequestScheduler::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::DramRequestScheduler")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<DramRequestScheduler>()
            .AddTraceSource("Enqueue",
                            "Dram Scheduler enqueue",
                            MakeTraceSourceAccessor(&DramRequestScheduler::m_tracedEnqueue),
                            "ns3::DramRequestScheduler::TracedCallback")
            .AddTraceSource("Dequeue",
                            "Dram Scheduler dequeue",
                            MakeTraceSourceAccessor(&DramRequestScheduler::m_tracedDequeue),
                            "ns3::DramRequestScheduler::TracedCallback")
        ;

    return tid;
}

void
DramRequestScheduler::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_lastSchduledReq = nullptr;
    m_readQueue.clear();
    m_writeQueue = {};
    m_rankList.clear();
    m_addrMap.clear();
    Object::DoDispose();
}

void
DramRequestScheduler::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    Object::DoInitialize();
}

void
DramRequestScheduler::EnqueueReq(Ptr<DramRequest> req)
{
    NS_LOG_FUNCTION(this);

    req->SetEnqueueSequence(m_nextEnqueueSequence++);

    if (req->GetType() == DramRequest::READ) {
        // check map first
        auto key = std::make_pair(req->GetChannelId(), req->GetBaseAddr());
        auto addr = m_addrMap.find(key);
        if (addr != m_addrMap.end() && addr->second) {
            // forward from wcache
            // update map
            m_addrMap.erase(addr);
            
            FinishedRequest finishedReq;
            finishedReq.type = DramRequest::READ;
            finishedReq.bufferId = req->GetBufferId();
            finishedReq.reqForward = true;
            finishedReq.size = req->GetSize();
            finishedReq.startTime = Simulator::Now();
            finishedReq.finishTime = Simulator::Now();

            if (HbStallTraceNow())
            {
                std::cout << "[HB_STALL] dram-scheduler-read-forward"
                          << " time_ns=" << Simulator::Now().GetNanoSeconds()
                          << " bundle=" << req->GetBufferId()
                          << " channel=" << req->GetChannelId()
                          << " size=" << req->GetSize()
                          << std::endl;
            }

            // mark read done
            Simulator::ScheduleNow(&DramRequestScheduler::m_reqDoneCallback, 
                this,
                finishedReq
            );
            
            // free wcache
            if (!m_freeWriteBuffer.IsNull()) {
                m_freeWriteBuffer();
            }

            return;
        }

        // enqueue to read queue
        m_readQueue.emplace_back(req);
        if (HbStallTraceNow())
        {
            std::cout << "[HB_STALL] dram-scheduler-read-enqueue"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " bundle=" << req->GetBufferId()
                      << " channel=" << req->GetChannelId()
                      << " size=" << req->GetSize()
                      << " read_queue=" << m_readQueue.size()
                      << std::endl;
        }

        // update stats
        m_stats.nTotalReceivedReadBytes += req->GetSize();
        if (req->IsLastChucnk()) {
            m_stats.nTotalReceivedReadPackets += 1;
        }
    } else if (req->GetType() == DramRequest::WRITE) {
        // enqueue it to write queue
        m_writeQueue.push(req);

        // update stats
        m_stats.nTotalReceivedWriteBytes += req->GetSize();
        if (req->IsLastChucnk()) {
            m_stats.nTotalReceivedReadPackets += 1;
        }

        // update map
        m_addrMap[{req->GetChannelId(), req->GetBaseAddr()}] = true;
    
        // update rank array
        m_rankList.emplace_back(req->GetRank());
        sort(m_rankList.begin(), m_rankList.end());
    } else {
        NS_ASSERT_MSG(false, "DramRequestScheduler::EnqueueBatch: unknown type");
    }

    m_tracedEnqueue();
    // set wake flag
    m_needWake = true;

    NS_ASSERT_MSG(m_writeQueue.size() == m_rankList.size(), 
        "DramRequestScheduler::EnqueueReq: rank list mismatch");

    Schedule();
}

bool
DramRequestScheduler::ScheduleNextReq()
{
    NS_LOG_FUNCTION(this);

    // schedule read first
    if (!m_readQueue.empty()) {
        m_lastSchduledReq = m_readQueue.front();
    } else if (!m_writeQueue.empty()) {
        m_lastSchduledReq = m_writeQueue.top();
        // skip canceled write
        while ((m_lastSchduledReq != nullptr) &&
            (m_addrMap.find({m_lastSchduledReq->GetChannelId(),
                             m_lastSchduledReq->GetBaseAddr()}) == m_addrMap.end())) {
            NS_ASSERT_MSG(!m_writeQueue.empty(), "DramRequestScheduler::ScheduleNextReq: write queue is empty!");
            m_writeQueue.pop();

            // update rank array
            NS_ASSERT_MSG(!m_rankList.empty(), "DramRequestScheduler::ScheduleNextReq: rank list is empty!");
            NS_ASSERT_MSG(m_rankList[0] == m_lastSchduledReq->GetRank(), 
                "DramRequestScheduler::ScheduleNextReq: rank mismatch");
            m_rankList.erase(m_rankList.begin());

            if (m_writeQueue.empty()) {
                m_lastSchduledReq = nullptr;
            } else {
                m_lastSchduledReq = m_writeQueue.top();
            }
        }
    }

    bool sendSuccess = false;
    // send batch request
    if (m_lastSchduledReq) {
        // std::cout << "scheduled one req" << std::endl;
        if (!m_sendRequest.IsNull()) {
            if (m_sendRequest(m_lastSchduledReq)) {
                sendSuccess = true;
                if (HbStallTraceNow() && m_lastSchduledReq->GetType() == DramRequest::READ)
                {
                    std::cout << "[HB_STALL] dram-scheduler-read-issue"
                              << " time_ns=" << Simulator::Now().GetNanoSeconds()
                              << " bundle=" << m_lastSchduledReq->GetBufferId()
                              << " channel=" << m_lastSchduledReq->GetChannelId()
                              << " size=" << m_lastSchduledReq->GetSize()
                              << " read_queue_before_pop=" << m_readQueue.size()
                              << std::endl;
                }
                // std::cout << "send batch success" << std::endl;
                if (m_lastSchduledReq->GetType() == DramRequest::READ) {
                    // std::cout << "pop out read req" << std::endl;
                    // pop batch packets from read request queue
                    NS_ASSERT_MSG(!m_readQueue.empty(), "DramRequestScheduler::ScheduleNextReq: read queue is empty!");
                    m_readQueue.pop_front();

                    m_stats.nTotalIssuedReadBytes += m_lastSchduledReq->GetSize();
                    if (m_lastSchduledReq->IsLastChucnk()) {
                        m_stats.nTotalIssuedReadPackets += 1;
                    }
                } else if (m_lastSchduledReq->GetType() == DramRequest::WRITE) {
                    // dequeue from write queue
                    // std::cout << "schedule write rank: " << m_lastSchduledReq->GetRank() << std::endl;
                    m_stats.nTotalIssuedWriteBytes += m_lastSchduledReq->GetSize();
                    if (m_lastSchduledReq->IsLastChucnk()) {
                        m_stats.nTotalIssuedWritePackets += 1;
                    }

                    NS_ASSERT_MSG(!m_writeQueue.empty(), "DramRequestScheduler::ScheduleNextReq: write queue is empty!");
                    m_writeQueue.pop();
                    // std::cout << "pop from write queue" << std::endl;
                    // update virtual to last dequeued rank
                    m_virtualTime = m_lastSchduledReq->GetRank();

                    // update map
                    m_addrMap.erase({m_lastSchduledReq->GetChannelId(),
                                     m_lastSchduledReq->GetBaseAddr()});

                    // update rank array
                    NS_ASSERT_MSG(!m_rankList.empty(), "DramRequestScheduler::ScheduleNextReq: rank list is empty!");
                    NS_ASSERT_MSG(m_rankList[0] == m_lastSchduledReq->GetRank(), 
                        "DramRequestScheduler::ScheduleNextReq: rank mismatch");
                    m_rankList.erase(m_rankList.begin());

                    // free wcache
                    if (!m_freeWriteBuffer.IsNull()) {
                        m_freeWriteBuffer();
                    }
                }

                m_tracedDequeue();
            } else {
                if (HbStallTraceNow() && m_lastSchduledReq->GetType() == DramRequest::READ)
                {
                    std::cout << "[HB_STALL] dram-scheduler-read-issue-failed"
                              << " time_ns=" << Simulator::Now().GetNanoSeconds()
                              << " bundle=" << m_lastSchduledReq->GetBufferId()
                              << " channel=" << m_lastSchduledReq->GetChannelId()
                              << " size=" << m_lastSchduledReq->GetSize()
                              << " read_queue=" << m_readQueue.size()
                              << std::endl;
                }
                // std::cout << "send failed" << std::endl;
            }
        } else {
            NS_ASSERT_MSG(false, "DramRequestScheduler::schedule_next_batch: dram send callback not set");
        }

        m_lastSchduledReq = nullptr;
    }

        
    if (!m_readQueue.empty() || !m_writeQueue.empty()) {
        m_needWake = true;
    } else {
        m_needWake = false;
    }

    NS_ASSERT_MSG(m_writeQueue.size() == m_rankList.size(), 
        "DramRequestScheduler::ScheduleNextReq: rank list mismatch");

    return sendSuccess;
}

void
DramRequestScheduler::Schedule()
{
    NS_LOG_FUNCTION(this);

    while (ScheduleNextReq()) {
        // continue until request cannot accept reqs
    }
}

void
DramRequestScheduler::SetSendRequestCallback(SendCallback sendRequest)
{
    NS_LOG_FUNCTION(this);
    m_sendRequest = sendRequest;
}

void
DramRequestScheduler::SetFreeWriteBufferCallback(FreeWriteBufferCallback freeWriteBuffer)
{
    NS_LOG_FUNCTION(this);
    m_freeWriteBuffer = freeWriteBuffer;
}

void
DramRequestScheduler::SetReqDoneCallback(ReqDoneCallback cb)
{
    NS_LOG_FUNCTION(this);
    m_reqDoneCallback = cb;
}

bool
DramRequestScheduler::NeedWake() const
{
    NS_LOG_FUNCTION(this);
    return m_needWake;
}

uint64_t
DramRequestScheduler::GetVirtualTime() const
{
    NS_LOG_FUNCTION(this);
    return m_virtualTime;
}

uint64_t
DramRequestScheduler::GetMedianRank() const
{
    NS_LOG_FUNCTION(this);
    size_t size = m_rankList.size();
    return m_rankList[size >> 1];
}

const DramRequestScheduler::Stats&
DramRequestScheduler::GetStats() const
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

}