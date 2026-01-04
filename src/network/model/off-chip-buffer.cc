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

#include "buffer-pool.h"
#include "dram-buffer-pool.h"
#include "sram-buffer-pool.h"
#include "packet.h"

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("OffChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OffChipBuffer);

DramRequestScheduler::DramRequestScheduler()
{
    NS_LOG_FUNCTION(this);
    m_currentType = MemorySystem::ReqType::READ;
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
            .SetGroupName("Network")
            .AddConstructor<DramRequestScheduler>()
            .AddAttribute(
                "ControllerId",
                "Dram Controller(Channel) ID ",
                UintegerValue(0),
                MakeUintegerAccessor(&DramRequestScheduler::SetControllerId, &DramRequestScheduler::GetControllerId),
                MakeUintegerChecker<uint32_t>(0, 8))
    ;

    return tid;
}

void
DramRequestScheduler::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_writeRequestQueue = nullptr;
    m_readRequestQueue = nullptr;
    Object::DoDispose();
}

void
DramRequestScheduler::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    if (GetWriteQueue() == nullptr) {
        SetWriteQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize", "1Kp"));
    }

    if (GetReadQueue() == nullptr) {
        SetReadQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize", "1Kp"));
    }

    NS_ASSERT_MSG(GetWriteQueue(), "DramRequestScheduler::DoInitialize: write queue not set");
    NS_ASSERT_MSG(GetReadQueue(), "DramRequestScheduler::DoInitialize: read queue not set");

    Object::DoInitialize();
}

void
DramRequestScheduler::EnqueueBatch(int batchId, MemorySystem::ReqType type, uint64_t baseAddr, uint64_t batchSize)
{
    NS_LOG_FUNCTION(this << batchId << type << baseAddr << batchSize);
    Ptr<MemorySystem::BatchReq> batch = Create<MemorySystem::BatchReq>(batchId, type, baseAddr, batchSize);

    bool success = true;

    if (type == MemorySystem::ReqType::READ) {
        success = m_readRequestQueue->Enqueue(batch);
    } else if (type == MemorySystem::ReqType::WRITE) {
        success = m_writeRequestQueue->Enqueue(batch);
    }

    NS_ASSERT_MSG(success, "DramRequestScheduler: EnqueuBatch failed");

    // try to schedule;
    schedule_next_batch();
}

void
DramRequestScheduler::schedule_next_batch()
{
    NS_LOG_FUNCTION(this);

    Ptr<MemorySystem::BatchReq> batch;
    if (!m_readRequestQueue->IsEmpty()) {
        m_currentType = MemorySystem::ReqType::READ;
        batch = m_readRequestQueue->Peek();
    } else if (!m_writeRequestQueue->IsEmpty()) {
        m_currentType = MemorySystem::ReqType::WRITE;
        batch = m_writeRequestQueue->Peek();
    }

    // send batch request
    if (batch) {
        if (m_sendRequest(batch)) {
            if (batch->m_type == MemorySystem::ReqType::READ) {
                m_readRequestQueue->Dequeue();
            } else if (batch->m_type == MemorySystem::ReqType::WRITE) {
                m_writeRequestQueue->Dequeue();
                // update write buffer
                m_freeWriteBuffer(batch);
            }
        }
    }
}

void
DramRequestScheduler::SetSendRequestCallback(Callback<bool, Ptr<MemorySystem::BatchReq>> sendRequest)
{
    NS_LOG_FUNCTION(this << sendRequest);
    m_sendRequest = sendRequest;
}

void
DramRequestScheduler::SetFreeWriteBufferCallback(Callback<bool, Ptr<MemorySystem::BatchReq>> freeWriteBuffer)
{
    NS_LOG_FUNCTION(this);
    m_freeWriteBuffer = freeWriteBuffer;
}

void 
DramRequestScheduler::SetControllerId(uint32_t controllerId)
{
    NS_LOG_FUNCTION(this);
    m_controllerId = controllerId;
}
    
uint32_t 
DramRequestScheduler::GetControllerId() const
{
    NS_LOG_FUNCTION(this);
    return m_controllerId;
}

void 
DramRequestScheduler::SetWriteQueue(Ptr<Queue<MemorySystem::BatchReq>> queue)
{
    NS_LOG_FUNCTION(this);
    m_writeRequestQueue = queue;
}
    
Ptr<Queue<MemorySystem::BatchReq>> 
DramRequestScheduler::GetWriteQueue() const
{
    NS_LOG_FUNCTION(this);
    return m_writeRequestQueue;
}
   
void 
DramRequestScheduler::SetReadQueue(Ptr<Queue<MemorySystem::BatchReq>> queue)
{
    NS_LOG_FUNCTION(this);
    m_readRequestQueue = queue;
}

Ptr<Queue<MemorySystem::BatchReq>> 
DramRequestScheduler::GetReadQueue() const
{
    NS_LOG_FUNCTION(this);
    return m_readRequestQueue;
}

TypeId
OffChipBuffer::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OffChipBuffer")
            .SetParent<Object>()
            .SetGroupName("Network")
            .AddConstructor<OffChipBuffer>()
            .AddAttribute(
                "OffChipBufferPool",
                "Buffer Pool for Off Chip Buffer",
                PointerValue(),
                MakePointerAccessor(&OffChipBuffer::SetOffChipBufferPool, &OffChipBuffer::GetOffChipBufferPool),
                MakePointerChecker<BufferPool>())
            .AddAttribute(
                "WriteBufferPool",
                "Buffer Pool for Write Buffer",
                PointerValue(),
                MakePointerAccessor(&OffChipBuffer::SetWriteBufferPool, &OffChipBuffer::GetWriteBufferPool),
                MakePointerChecker<BufferPool>())
            .AddAttribute(
                "MemorySystem",
                "Dram Simulator in the back",
                PointerValue(),
                MakePointerAccessor(&OffChipBuffer::SetMemorySystem, &OffChipBuffer::GetMemorySystem),
                MakePointerChecker<MemorySystem>())
            .AddAttribute(
                "ChannelNum",
                "Number of Dram Channels",
                UintegerValue(8),
                MakeUintegerAccessor(&OffChipBuffer::SetNDramChannel, &OffChipBuffer::GetNDramChannel),
                MakeUintegerChecker<uint32_t>())
            .AddTraceSource("WriteBufferWrite",
                            "Write to Write Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferWrite),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WriteBufferRead",
                            "Read from Write Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferRead),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramWrite",
                            "Write a bundle to Dram",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferWrite),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramRead",
                            "Read from Dram",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferRead),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramWriteDone",
                            "Write to Dram done",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferWriteDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramReadDone",
                            "Read from Dram done",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferReadDone),
                            "ns3::OffChipBuffer::TracedCallback")
    ;
    
    return tid;
}

OffChipBuffer::OffChipBuffer()
    : m_needWake(false)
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

    NS_ASSERT_MSG(m_nDramChannel > 0, "OffChipBuffer::DoInitialize: dram channel can not be 0");

    if (!m_offChipBufferPool) {
        // default 2GB dram with 8KB buffer
        // default 2MB on chip buffer
        m_offChipBufferPool = CreateObjectWithAttributes<DramBufferPool>(
            "BufferSize", UintegerValue(1 << 13),
            "TotalBufferNum", UintegerValue(1 << 18)
        );
    }

    if (!m_writeBufferPool) {
        // default 64KB write buffer
        // default 2MB on chip buffer
        m_writeBufferPool = CreateObjectWithAttributes<SramBufferPool>(
            "BufferSize", UintegerValue(1 << 9),
            "TotalBufferNum", UintegerValue(1 << 12)
        );
    }

    NS_ASSERT_MSG(m_offChipBufferPool, "OffChipBuffer::DoInitialize: dram buffer pool not set");
    NS_ASSERT_MSG(m_writeBufferPool, "OffChipBuffer::DoInitialize: write buffer pool not set");

    m_offChipBufferPool->Initialize();
    m_writeBufferPool->Initialize();

    if (m_schedulers.empty() || m_schedulers.size() != m_nDramChannel) {
        m_schedulers.resize(m_nDramChannel);
    }

    for (uint32_t ch = 0; ch < m_nDramChannel; ch++) {
        if (m_schedulers[ch] == nullptr) {
            m_schedulers[ch] = CreateObjectWithAttributes<DramRequestScheduler>("ControllerId", UintegerValue(ch));
            NS_ASSERT_MSG(m_schedulers[ch], "OffChipBuffer::DoInitialize: dram scheduler not set");
            m_schedulers[ch]->Initialize();
        }
    }

    if (!m_memorySystem) {
        // default 2G/1Tbps hbm instance
        m_memorySystem = CreateObjectWithAttributes<MemorySystem>(
            "DramSize", UintegerValue(2L << 30),
            "DramAtomicOpsize", UintegerValue(32)
        );
    }

    NS_ASSERT_MSG(m_memorySystem, "OffChipBuffer::DoInitialize: memory system not set");
    m_memorySystem->Initialize();

    Object::DoInitialize();
}

void
OffChipBuffer::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_memorySystem = nullptr;
    m_offChipBufferPool = nullptr;
    Object::DoDispose();
}

void
OffChipBuffer::SetDramMaxSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_memorySystem->SetDramMaxSize(size);
}

uint64_t
OffChipBuffer::GetDramMaxSize() const
{
    NS_LOG_FUNCTION(this);
    return m_memorySystem->GetDramMaxSize();
}

uint64_t
OffChipBuffer::GetOffChipBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBufferPool->GetBufferSize();
}

uint64_t
OffChipBuffer::GetNFreeOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBufferPool->GetNFreeBuffer();
}

uint64_t
OffChipBuffer::GetNAllocatedOffChipBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBufferPool->GetNAllocatedBuffer();
}

uint64_t
OffChipBuffer::GetWriteBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_writeBufferPool->GetBufferSize();
}

uint64_t
OffChipBuffer::GetNFreeWriteBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_writeBufferPool->GetNFreeBuffer();
}

uint64_t
OffChipBuffer::GetNAllocatedWriteBuffer() const
{
    NS_LOG_FUNCTION(this);
    return m_writeBufferPool->GetNAllocatedBuffer();
}

void
OffChipBuffer::Write(PacketBundle &packetBundle)
{
    NS_LOG_FUNCTION(this << packetBundle.m_sramBufferOccupy << packetBundle.m_dramBufferOccupy);
    std::vector<Ptr<Packet>> &packet_stored = packetBundle.m_packetStored;
    uint64_t sram_buffer_occupy = packetBundle.m_sramBufferOccupy;
    uint64_t dram_buffer_occupy = packetBundle.m_dramBufferOccupy;

    // allocate write buffer
    uint64_t write_buffer_id;
    NS_ASSERT_MSG(
        m_writeBufferPool->Alloc(packet_stored, sram_buffer_occupy, write_buffer_id),
        "OffChipBuffer: Write Buffer Allocate failed"
    );

    m_traceWriteBufferWrite(GetObject<Node>());

    // allocate dram buffer
    uint64_t dram_buffer_id;
    NS_ASSERT_MSG(
        m_offChipBufferPool->Alloc(packet_stored, dram_buffer_occupy, dram_buffer_id),
        "OffChipBuffer: Dram Buffer Allocate failed"
    );

    // check if need wakeup
    uint64_t write_buffer_size = m_writeBufferPool->GetBufferSize();
    uint64_t dram_buffer_size = m_offChipBufferPool->GetBufferSize();
    uint64_t write_buffer_min = dram_buffer_size / write_buffer_size;
    uint64_t write_buffer_remain = m_writeBufferPool->GetNFreeBuffer();
    uint64_t dram_buffer_remain = m_offChipBufferPool->GetNFreeBuffer();

    if (write_buffer_remain < write_buffer_min || dram_buffer_remain < 1) {
        // stop evict to off chip
        m_needWake = true;
    }
    m_traceDramBufferWrite(GetObject<Node>());

    // send write batch to scheduler
    uint64_t buffer_size = m_offChipBufferPool->GetBufferSize();
    uint64_t base_addr = dram_buffer_id * buffer_size;
    std::size_t num_scheduler = GetNScheduler();
    uint64_t sub_buffer_size = buffer_size / num_scheduler;
    for (auto &scheduler : m_schedulers) {
      scheduler->EnqueueBatch(dram_buffer_id, MemorySystem::WRITE, base_addr, sub_buffer_size);
      base_addr += sub_buffer_size;
    }
}

void
OffChipBuffer::Read(PacketBundle &packetBundle)
{
    NS_LOG_FUNCTION(this << packetBundle.m_sramBufferOccupy << packetBundle.m_dramBufferOccupy);
    std::vector<Ptr<Packet>> &packet_stored = packetBundle.m_packetStored;

    // get dram buffer attribute
    int buffer_id = packet_stored[0]->GetDramBufferId();
    uint64_t buffer_size = m_offChipBufferPool->GetBufferSize();

    // send read batch to scheduler
    uint64_t base_addr = buffer_id * buffer_size;
    std::size_t num_scheduler = GetNScheduler();
    uint64_t sub_buffer_size = buffer_size / num_scheduler;
    for (auto &scheduler : m_schedulers) {
      scheduler->EnqueueBatch(buffer_id, MemorySystem::READ, base_addr, sub_buffer_size);
      base_addr += sub_buffer_size;
    }
}

void
OffChipBuffer::SetOffChipBufferPool(Ptr<BufferPool> offChipBufferPool) 
{
    NS_LOG_FUNCTION(this << offChipBufferPool);
    m_offChipBufferPool = offChipBufferPool;
}

Ptr<BufferPool>
OffChipBuffer::GetOffChipBufferPool() const
{
    NS_LOG_FUNCTION(this);
    return m_offChipBufferPool;
}

void
OffChipBuffer::SetWriteBufferPool(Ptr<BufferPool> writeBufferPool) 
{
    NS_LOG_FUNCTION(this << writeBufferPool);
    m_writeBufferPool = writeBufferPool;
}

Ptr<BufferPool>
OffChipBuffer::GetWriteBufferPool() const
{
    NS_LOG_FUNCTION(this);
    return m_writeBufferPool;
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

std::size_t
OffChipBuffer::GetNScheduler()
{
    NS_LOG_FUNCTION(this);
    return m_schedulers.size();
}

bool
OffChipBuffer::Send(Ptr<MemorySystem::BatchReq> batch)
{
    NS_LOG_FUNCTION(this);
    return m_memorySystem->Send(batch);
}

void
OffChipBuffer::SendDone(int controllerId)
{
    NS_LOG_FUNCTION(this);

    Ptr<DramRequestScheduler> scheduler = m_schedulers[controllerId];
    NS_ASSERT(scheduler);

    scheduler->schedule_next_batch();
}

void
OffChipBuffer::RequestDone(int bufferId, MemorySystem::ReqType reqType)
{
    NS_LOG_FUNCTION(this);

    if (reqType == MemorySystem::ReqType::READ) {
        ReadCallback(bufferId);
    } else if (reqType == MemorySystem::ReqType::WRITE) {
        WriteCallback(bufferId);
    }
}

void
OffChipBuffer::WriteCallback(int bufferId)
{
    NS_LOG_FUNCTION(this);
    uint64_t write_size = m_memorySystem->GetDramAtomicOpsize();
    m_offChipBufferPool->AddStoredSize(bufferId, write_size);
    
    if (m_offChipBufferPool->GetBufferSize() == m_offChipBufferPool->GetStoredSize(bufferId)) {
        // write complete
        m_traceDramBufferWriteDone(GetObject<Node>());
    }
}

void
OffChipBuffer::ReadCallback(int bufferId)
{
    NS_LOG_FUNCTION(this);

    std::vector<Ptr<Packet>> packet_stored;
    uint64_t read_size = m_memorySystem->GetDramAtomicOpsize();

    if (m_offChipBufferPool->Free(bufferId, read_size, packet_stored)) {
        // read complete
        m_traceDramBufferRead(GetObject<Node>());
        m_traceDramBufferReadDone(GetObject<Node>());

        // callback
        for (auto &packet : packet_stored) {
            m_readComplete(packet);
        }
    }
}

void
OffChipBuffer::FreeWriteBuffer(MemorySystem::BatchReq batch) 
{
    NS_LOG_FUNCTION(this);
    int buffer_id = batch.m_batchId;
    uint64_t size = batch.m_batchSize;
    std::vector<Ptr<Packet>> packet_stored_dram;
    std::vector<Ptr<Packet>> packet_stored_write_buffer;

    if (m_offChipBufferPool->Free(buffer_id, size, packet_stored_dram, true)) {
        // one batch has been send to dram, evict next batch from voq
        
        // free write buffer
        int write_buffer_id = packet_stored_dram[0]->GetSramBufferId();
        m_writeBufferPool->Free(write_buffer_id, GetWriteBufferSize(), packet_stored_write_buffer);

        m_traceWriteBufferRead(GetObject<Node>());

        // evict next batch
        if (m_needWake && !m_evictNextBatch.IsNull()) {
            // prevent wakeup storm
            m_needWake = false;
            // schedule it to the last of event list
            Simulator::ScheduleNow(&OffChipBuffer::m_evictNextBatch, this);
        }

        // dram enqueue
        m_dramEnqueue(packet_stored_dram);
    }
}

void
OffChipBuffer::SetEvictCallback(EvictCallback evictCallback)
{
    NS_LOG_FUNCTION(this);
    m_evictNextBatch = evictCallback;
}

void
OffChipBuffer::SetDramEnqueueCallback(DramEnqueueCallback dramEnqueueCallback)
{
    NS_LOG_FUNCTION(this);
    m_dramEnqueue = dramEnqueueCallback;
}

void
OffChipBuffer::SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback)
{
    NS_LOG_FUNCTION(this);
    m_readComplete = readCompleteCallback;
}

} // namespace ns3
