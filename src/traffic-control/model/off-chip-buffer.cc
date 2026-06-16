/*
 * Copyright (c) 2022 Xi'an Jiaotong University
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Authors: Shunlei Yang <yxlzqmysl0405@stu.xjtu.edu.cn>
 */

#include "off-chip-buffer.h"
#include "dram-bundle.h"
#include "dram-scheduler.h"
#include "traffic-manager.h"

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"
#include "ns3/string.h"
#include "ns3/callback.h"

#include <cstdint>
#include <cstdlib>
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

namespace ns3 
{

NS_LOG_COMPONENT_DEFINE("OffChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OffChipBuffer);

TypeId
OffChipBuffer::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OffChipBuffer")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
            .AddConstructor<OffChipBuffer>()
            .AddAttribute(
                "WCacheChunckSize",
                "The size of one wcache slot",
                UintegerValue(OffChipBuffer::DEFAULT_WCACHE_CHUNCK_SIZE),
                MakeUintegerAccessor(&OffChipBuffer::SetWcacheChunckSize, &OffChipBuffer::GetWcacheChunckSize),
                MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "WCacheChunckNum",
                "The total number of wcache slots",
                UintegerValue(OffChipBuffer::DEFAULT_WCACHE_CHUNCK_NUM),
                MakeUintegerAccessor(&OffChipBuffer::SetNTotalWcacheChunck, &OffChipBuffer::GetNTotalWcacheChunck),
                MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "DramBufferSize",
                "The size of one dram buffer",
                UintegerValue(OffChipBuffer::DEFAULT_DRAM_BUFFER_SIZE),
                MakeUintegerAccessor(&OffChipBuffer::SetOffChipBufferSize, &OffChipBuffer::GetOffChipBufferSize),
                MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "DramBufferNum",
                "The total number of wcache slots",
                UintegerValue(OffChipBuffer::DEFAULT_DRAM_BUFFER_NUM),
                MakeUintegerAccessor(&OffChipBuffer::SetNTotalOffChipBuffer, &OffChipBuffer::GetNTotalOffChipBuffer),
                MakeUintegerChecker<uint32_t>())
            .AddTraceSource("WcacheAlloc",
                            "Alloca Wcache Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheAlloc),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WcacheFree",
                            "Free Wcache Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheFree),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WcacheWriteDone",
                            "Write Buffer Write Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheWriteDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WcacheReadDone",
                            "Write Buffer Read Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheReadDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramBufferAlloc",
                            "Alloc one dram bundle",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferAlloc),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramBufferFree",
                            "Free one dram bundle",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferFree),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramWriteDone",
                            "Dram Write Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferWriteDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramReadDone",
                            "Dram Read Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferReadDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramSchedulerEnqueue",
                            "Dram Scheduler Enqueue",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramSchedulerEnqueue),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramSchedulerDequeue",
                            "Dram Scheduler Dequeue",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramSchedulerDequeue),
                            "ns3::OffChipBuffer::TracedCallback")
    ;
    
    return tid;
}

OffChipBuffer::Stats::Stats()
    : m_nAllocatedWcacheChunck(0),
    m_nAllocatedDramBuffer(0)
{
    NS_LOG_FUNCTION(this);
}

OffChipBuffer::OffChipBuffer()
{
    NS_LOG_FUNCTION(this);
}

OffChipBuffer::~OffChipBuffer()
{
    NS_LOG_FUNCTION(this);
}

void
OffChipBuffer::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < m_dramBufferNum; i++) {
        m_freeDramBundleBuffer.emplace_back(i);
    }

    NS_ASSERT_MSG(m_scheduler, "OffChipBuffer::DoInitialize: dram scheduler not set");
    m_scheduler->Initialize();

    NS_ASSERT_MSG(m_memorySystem, "OffChipBuffer::DoInitialize: memory system not set");
    m_memorySystem->Initialize();

    Object::DoInitialize();
}

void
OffChipBuffer::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_freeDramBundleBuffer.clear();
    m_allocatedDramBundleBuffer.clear();
    m_themisReadbackBundles.clear();
    m_scheduler = nullptr;
    m_memorySystem = nullptr;
    Object::DoDispose();
}

void
OffChipBuffer::SetOffChipBufferSize(uint32_t size)
{
    NS_LOG_FUNCTION(this);
    m_dramBufferSize = size;
}

uint32_t
OffChipBuffer::GetOffChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_dramBufferSize;
}

uint32_t
OffChipBuffer::GetNFreeOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_dramBufferNum - m_stats.m_nAllocatedDramBuffer;
}

uint32_t
OffChipBuffer::GetNAllocatedOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.m_nAllocatedDramBuffer;
}

void
OffChipBuffer::SetNTotalOffChipBuffer(uint32_t num)
{
    NS_LOG_FUNCTION(this);
    m_dramBufferNum = num;
}

uint32_t
OffChipBuffer::GetNTotalOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_dramBufferNum;
}

void 
OffChipBuffer::SetWcacheChunckSize(uint32_t size) 
{
    NS_LOG_FUNCTION(this);
    m_wcacheChunckSize = size;
}

uint32_t 
OffChipBuffer::GetWcacheChunckSize() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheChunckSize;
}

void 
OffChipBuffer::SetNTotalWcacheChunck(uint32_t num)
{
    NS_LOG_FUNCTION(this);
    m_wcacheChunckNum = num;
}

uint32_t 
OffChipBuffer::GetNTotalWcacheChunck() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheChunckNum;
}

uint32_t 
OffChipBuffer::GetNFreeWcacheCunck() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheChunckNum - m_stats.m_nAllocatedWcacheChunck;
}

uint32_t 
OffChipBuffer::GetNAllocatedWcacheChunck() const
{
    NS_LOG_FUNCTION(this);
    return m_stats.m_nAllocatedWcacheChunck;
}

const OffChipBuffer::Stats&
OffChipBuffer::GetStats() const
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

void
OffChipBuffer::Write(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);
    uint32_t wcacheChunckOccupy = item->GetPacket()->GetWcacheChunckOccupy();
    uint32_t dramBundleId = item->GetPacket()->GetDramBundleId();

    Ptr<DramBundle> bundle = GetDramBundle(dramBundleId);
    NS_ASSERT_MSG(bundle, "OffChipBuffer::Write: cannot get dram bundle");

    item->GetPacket()->SetLocation(Packet::Location::DRAM);

    // allocate wcache
    AllocWCacheSlots(wcacheChunckOccupy);

    // send write batch to scheduler
    for (uint32_t i = 0; i < wcacheChunckOccupy; i++) {
        Ptr<DramRequest> req = Create<DramRequest>();

        uint32_t offset = item->GetPacket()->GetDramBundleOffset();
        uint32_t channelId = bundle->GetChannelIdMap(offset + i);
        
        req->SetType(DramRequest::WRITE);
        req->SetBufferId(dramBundleId);
        req->SetBaseAddr(bundle->GetBaseAddr());
        req->SetSize(GetWcacheChunckSize());
        req->SetChannelId(channelId);
        req->SetRank(item->GetPacket()->GetRank());

        if (i == wcacheChunckOccupy - 1) {
            req->MarkLastChunck();
        }

        m_scheduler->EnqueueReq(req);
    }
}

void
OffChipBuffer::Read(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this);

    uint32_t dramBundleId = item->GetPacket()->GetDramBundleId();
    Ptr<DramBundle> bundle = GetDramBundle(dramBundleId);
    NS_ASSERT_MSG(bundle, "OffChipBuffer::Read: cannot get dram bundle");

    uint32_t wcacheChunckOccupy = item->GetPacket()->GetWcacheChunckOccupy();
    if (HbStallTraceNow())
    {
        std::cout << "[HB_STALL] offchip-read-start"
                  << " time_ns=" << Simulator::Now().GetNanoSeconds()
                  << " bundle=" << dramBundleId
                  << " uid=" << item->GetPacket()->GetUid()
                  << " port=" << item->GetPacket()->GetTmDstPort()
                  << " offset=" << item->GetPacket()->GetDramBundleOffset()
                  << " chunks=" << wcacheChunckOccupy
                  << " bundle_current=" << bundle->GetCurrentSize()
                  << std::endl;
    }

    // send read batch to scheduler
    for (uint32_t i = 0; i < wcacheChunckOccupy; i++) {
        Ptr<DramRequest> req = Create<DramRequest>();

        uint32_t offset = item->GetPacket()->GetDramBundleOffset();
        uint32_t channelId = bundle->GetChannelIdMap(offset + i);

        req->SetType(DramRequest::READ);
        req->SetBufferId(dramBundleId);
        req->SetBaseAddr(bundle->GetBaseAddr());
        req->SetSize(GetWcacheChunckSize());
        req->SetChannelId(channelId);
        req->SetRank(item->GetPacket()->GetRank());

        if (i == wcacheChunckOccupy - 1) {
            req->MarkLastChunck();
        }

        m_scheduler->EnqueueReq(req);
    }
}

Ptr<DramBundle>
OffChipBuffer::GetDramBundle(uint32_t id)
{
    NS_LOG_FUNCTION(this);

    auto bundle = m_allocatedDramBundleBuffer.find(id);
    if (bundle != m_allocatedDramBundleBuffer.end()) {
        return bundle->second;
    }

    return nullptr;
}

Ptr<DramBundle>
OffChipBuffer::AllocDramBundle()
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(!m_freeDramBundleBuffer.empty(),
                  "OffChipBuffer::AllocDramBundle: no more bundles");

    uint32_t id = m_freeDramBundleBuffer.front();
    m_freeDramBundleBuffer.pop_front();

    Ptr<DramBundle> bundle = Create<DramBundle>();
    NS_ASSERT_MSG(bundle, "OffChipBuffer::AllocDramBundle: alloc bundle failed");

    bundle->SetDramBundleId(id);
    bundle->SetBaseAddr(id * GetWcacheChunckSize());
    bundle->SetCurrentSize(0);
    bundle->SetNextOffset(0);
    bundle->SetWcacheChunckOccupy(0);
    bundle->SetRank(0);
    bundle->SetNextMapOffset(0);

    m_allocatedDramBundleBuffer[id] = bundle;
    // std::cout << "alloc bundle with id: " << id << std::endl;

    // trace dram alloc
    m_stats.m_nAllocatedDramBuffer += 1;
    m_traceDramBufferAlloc(GetObject<Node>());

    return bundle;
}

void
OffChipBuffer::FreeDramBundle(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(bundle, "OffChipBuffer::FreeDramBundle: bundle should not be null");

    uint32_t id = bundle->GetDramBundleId();
    bundle->CleanUp();

    auto erased = m_allocatedDramBundleBuffer.erase(id);
    NS_ASSERT_MSG(erased == 1,
                  "OffChipBuffer::FreeDramBundle: bundle is not allocated");
    m_freeDramBundleBuffer.emplace_back(id);

    // std::cout << "free bundle with id: " << id << std::endl;

    m_stats.m_nAllocatedDramBuffer -= 1;
    m_traceDramBufferFree(GetObject<Node>());
}

void
OffChipBuffer::MapChannelId(Ptr<DramBundle> bundle)
{
    NS_LOG_FUNCTION(this);
    uint32_t channelNum = m_memorySystem->GetNDramChannel();
    uint32_t mapOffsetStart = bundle->GetNextMapOffset();
    uint32_t nextOffset = bundle->GetNextOffset(); 

    for (uint32_t off = mapOffsetStart; off < nextOffset; off++) {
        uint32_t id = rand() % channelNum;
        // std::cout << "map off: " << off << std::endl;
        while (bundle->IsChannelUsed(id)) {
            id = rand() % channelNum;
            // std::cout << id << std::endl;
        }
        bundle->MarkChannelUsed(id);
        bundle->SetChannelIdMap(off, id);
        bundle->SetNextMapOffset(off + 1);
    }
}

void
OffChipBuffer::SetMemorySystem(Ptr<MemorySystem> memorySystem)
{
    NS_LOG_FUNCTION(this);
    m_memorySystem = memorySystem;
    
    // set callback
    m_memorySystem->SetReqSendCallback(MakeCallback(&OffChipBuffer::SendDone, this));
    m_memorySystem->SetReqDoneCallback(MakeCallback(&OffChipBuffer::RequestDone, this));
}

Ptr<MemorySystem>
OffChipBuffer::GetMemorySystem() const
{
    NS_LOG_FUNCTION(this);
    return m_memorySystem;
}

void
OffChipBuffer::SetDramScheduler(Ptr<DramRequestScheduler> scheduler)
{
    NS_LOG_FUNCTION(this);
    m_scheduler = scheduler;

    m_scheduler->SetReqDoneCallback(MakeCallback(&OffChipBuffer::RequestDone, this));
    m_scheduler->SetSendRequestCallback(MakeCallback(&OffChipBuffer::Send, this));
    m_scheduler->SetFreeWriteBufferCallback(MakeCallback(&OffChipBuffer::FreeWCacheSlots, this));

    m_scheduler->TraceConnectWithoutContext(
        "Enqueue", 
        MakeCallback(&OffChipBuffer::DramSchedulerEnqueued, this));

    m_scheduler->TraceConnectWithoutContext(
        "Dequeue", 
        MakeCallback(&OffChipBuffer::DramSchedulerDequeued, this));

    // std::cout << "connect dram scheduler trace" << std::endl;
}

Ptr<DramRequestScheduler>
OffChipBuffer::GetDramScheduler() const
{
    NS_LOG_FUNCTION(this);
    return m_scheduler;
}

bool
OffChipBuffer::Send(Ptr<DramRequest> req)
{
    NS_LOG_FUNCTION(this);

    // std::cout << "before send req" << std::endl; 
    bool ok = m_memorySystem->Send(req);

    uint32_t dramBundleId = req->GetBufferId();
    uint32_t channelId = req->GetChannelId();

    Ptr<DramBundle> bundle = GetDramBundle(dramBundleId);
    NS_ASSERT_MSG(bundle, "OffChipBuffer::Send: cannot get dram bundle");

    // trace queuing delay
    if (ok) {
        if (req->GetType() == DramRequest::Type::READ) {
            for (auto &item : bundle->GetItems()) {
                uint32_t offset = item->GetPacket()->GetDramBundleOffset();
                for (uint32_t i = 0; i < item->GetPacket()->GetWcacheChunckOccupy(); i++) {
                    if (channelId == bundle->GetChannelIdMap(offset + i)) {
                        item->GetPacket()->SetQueueEnd(Simulator::Now());
                    }
                }
            }
        }
    }

    return ok;
}

void
OffChipBuffer::SendDone()
{
    NS_LOG_FUNCTION(this);

    Ptr<DramRequestScheduler> scheduler = GetDramScheduler();
    NS_ASSERT_MSG(scheduler, "OffChipBuffer::SendDone: can not get scheduler");

    if (scheduler->NeedWake()) {
        Simulator::Schedule(m_memorySystem->GetCurrentTime() - Simulator::Now(), 
            [=]() {
                scheduler->Schedule();
        });
    }
}

void
OffChipBuffer::RequestDone(FinishedRequest req)
{
    NS_LOG_FUNCTION(this);

    if (req.type == DramRequest::READ) {
        if (!req.reqForward) {
            m_traceDramBufferReadDone(req.size);
        }

        uint32_t id = req.bufferId;
        Ptr<DramBundle> bundle = GetDramBundle(id);
        NS_ASSERT_MSG(bundle, "OffChipBuffer::RequestDone: cannot get dram bundle");
        uint32_t beforeSize = bundle->GetCurrentSize();
        bundle->Free(req.size);
        if (HbStallTraceNow())
        {
            std::cout << "[HB_STALL] offchip-read-done"
                      << " time_ns=" << Simulator::Now().GetNanoSeconds()
                      << " bundle=" << id
                      << " req_size=" << req.size
                      << " before=" << beforeSize
                      << " after=" << bundle->GetCurrentSize()
                      << " forward=" << req.reqForward
                      << " req_start_ns=" << req.startTime.GetNanoSeconds()
                      << " req_finish_ns=" << req.finishTime.GetNanoSeconds()
                      << std::endl;
        }

        if (bundle->GetCurrentSize() == 0) {
            auto items = bundle->GetItems();

            if (m_themisReadbackBundles.count(id)) {
                m_themisReadbackBundles.erase(id);
                if (!m_themisReadbackComplete.IsNull()) {
                    m_themisReadbackComplete(bundle, items);
                }
                FreeDramBundle(bundle);
            } else {
                // free this bundle
                if (HbStallTraceNow())
                {
                    std::cout << "[HB_STALL] offchip-bundle-complete"
                              << " time_ns=" << Simulator::Now().GetNanoSeconds()
                              << " bundle=" << id
                              << " items=" << items.size()
                              << std::endl;
                }
                FreeDramBundle(bundle);

                // callback
                for (auto &item : items) {
                    // update time
                    item->GetPacket()->SetArrive(req.startTime);
                    item->GetPacket()->SetDepart(req.finishTime);
                    // update location
                    item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
                    // update stats
                    item->GetPacket()->SetDramBundleId(0);
                    item->GetPacket()->SetDramBundleOffset(0);
                    item->GetPacket()->SetWcacheChunckOccupy(0);
                    m_readComplete(item);
                }
            }
        }
    } else if (req.type == DramRequest::WRITE) {
        m_traceDramBufferWriteDone(req.size);
    } else {
        NS_ASSERT_MSG(false, "OffChipBuffer::RequestDone: Unknown Request");
    }
}

void
OffChipBuffer::AllocWCacheSlots(uint32_t num)
{
    NS_LOG_FUNCTION(this);
    m_stats.m_nAllocatedWcacheChunck += num;

    m_traceWcacheAlloc(GetObject<Node>());

    // wcache write finished immediately
    m_traceWcacheWriteDone(num * GetWcacheChunckSize());
}

void
OffChipBuffer::FreeWCacheSlots() 
{
    NS_LOG_FUNCTION(this);

    m_stats.m_nAllocatedWcacheChunck -= 1;

    m_traceWcacheFree(GetObject<Node>());

    // wcache write finished immediately
    m_traceWcacheReadDone(GetWcacheChunckSize());

    // try evict next batch
    if (GetNFreeWcacheCunck() * GetWcacheChunckSize() >= GetOffChipBufferSize()) {
        // std::cout << "try evict next batch" << std::endl;
        m_evictNextBatch();
    }
}

void
OffChipBuffer::SetEvictCallback(EvictCallback evictCallback)
{
    NS_LOG_FUNCTION(this);
    m_evictNextBatch = evictCallback;
}

void
OffChipBuffer::SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback)
{
    NS_LOG_FUNCTION(this);
    m_readComplete = readCompleteCallback;
}

void
OffChipBuffer::RegisterThemisReadbackBundle(uint32_t bundleId)
{
    NS_LOG_FUNCTION(this);
    m_themisReadbackBundles.insert(bundleId);
}

void
OffChipBuffer::SetThemisReadbackCompleteCallback(ThemisReadbackCompleteCallback cb)
{
    NS_LOG_FUNCTION(this);
    m_themisReadbackComplete = cb;
}

void
OffChipBuffer::DramSchedulerEnqueued()
{
    NS_LOG_FUNCTION(this);
    m_traceDramSchedulerEnqueue(GetObject<Node>());
    // std::cout << "dram scheduler enqueue" << std::endl;
}

void
OffChipBuffer::DramSchedulerDequeued()
{
    NS_LOG_FUNCTION(this);
    m_traceDramSchedulerDequeue(GetObject<Node>());
    // std::cout << "dram scheduler dequeue" << std::endl;
}

uint64_t
OffChipBuffer::GetMedianRank()
{
    NS_LOG_FUNCTION(this);
    return m_scheduler->GetMedianRank();
}

uint64_t
OffChipBuffer::GetVirtualTime()
{
    NS_LOG_FUNCTION(this);
    return m_scheduler->GetVirtualTime();
}

} // namespace ns3
