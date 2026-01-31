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

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"
#include "ns3/pointer.h"
#include "ns3/string.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ns3 
{
NS_LOG_COMPONENT_DEFINE("OffChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OffChipBuffer);

DramRequestScheduler::DramRequestScheduler()
    : m_needWake(false)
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
            .SetGroupName("TrafficControl")
            .AddConstructor<DramRequestScheduler>()
            .AddAttribute(
                "WriteRankNum",
                "Number of rank of write requests",
                UintegerValue(OffChipBuffer::DEFAULT_WRITE_RANKS),
                MakeUintegerAccessor(&DramRequestScheduler::SetNWriteRank, &DramRequestScheduler::GetNWriteRank),
                MakeUintegerChecker<uint32_t>(1, OffChipBuffer::DEFAULT_WRITE_RANKS))
    ;

    return tid;
}

void
DramRequestScheduler::DoDispose()
{
    NS_LOG_FUNCTION(this);
    Object::DoDispose();
}

void
DramRequestScheduler::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    if (m_requestQueues.empty() || m_requestQueues.size() != m_nWriteRank + 1) {
        m_requestQueues.resize(m_nWriteRank + 1);
    }

    if (GetReadRequestQueue() == nullptr) {
        Ptr<InternalQueue> queue = CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
            "MaxSize", QueueSizeValue(QueueSize("100MB"))
        ); // set enough size
        NS_ASSERT_MSG(queue, "DramRequestScheduler::DoInitialize: create queue failed");
        SetReadRequestQueue(queue);
    }

    for (size_t i = 0; i < m_nWriteRank; i++) {
        if (GetWriteRequestQueue(i) == nullptr) {
            Ptr<InternalQueue> queue = CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>(
                "MaxSize", QueueSizeValue(QueueSize("100MB"))
            ); // set enough size
            NS_ASSERT_MSG(queue, "DramRequestScheduler::DoInitialize: create queue failed");
            SetWriteRequestQueue(queue, i);   
        }
    }

    Object::DoInitialize();
}

void
DramRequestScheduler::SetNWriteRank(uint32_t nWritePriority)
{
    NS_LOG_FUNCTION(this);
    m_nWriteRank = nWritePriority;
}

uint32_t
DramRequestScheduler::GetNWriteRank() const
{
    NS_LOG_FUNCTION(this);
    return m_nWriteRank;
}

void
DramRequestScheduler::SetReadRequestQueue(Ptr<InternalQueue> queue)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(m_requestQueues.size() > 0, "DramRequestScheduler::SetReadRequestQueue: request queue is now empty");
    m_requestQueues[0] = queue;
}

Ptr<DramRequestScheduler::InternalQueue>
DramRequestScheduler::GetReadRequestQueue() const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(m_requestQueues.size() > 0, "DramRequestScheduler::GetReadRequestQueue: request queue is now empty");
    
    Ptr<InternalQueue> queue = m_requestQueues[0];
    return queue;
}

void
DramRequestScheduler::SetWriteRequestQueue(Ptr<InternalQueue> queue, std::size_t i)
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(i < m_requestQueues.size() - 1, "DramRequestScheduler::SetWriteRequestQueue: request queue index overflow");
    m_requestQueues[i + 1] = queue;
}

Ptr<DramRequestScheduler::InternalQueue>
DramRequestScheduler::GetWriteRequestQueue(std::size_t i) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT_MSG(i < m_requestQueues.size() - 1, "DramRequestScheduler::GetWriteRequestQueue: request queue index overflow");
    Ptr<InternalQueue> queue = m_requestQueues[i + 1];
    return queue;
}

void
DramRequestScheduler::EnqueueBatch(std::vector<Ptr<QueueDiscItem>>& items, MemorySystem::ReqType type)
{
    NS_LOG_FUNCTION(this);
    
    uint32_t rank = items[0]->GetPacket()->GetRank();
    // check all packets in the batch has same rank
    // then enqueue this batch into the request queue
    for (auto item: items) {
        NS_ASSERT_MSG(rank == item->GetPacket()->GetRank(), "DramRequestScheduler::EnqueueBatch: rank mismatch");
        if (type == MemorySystem::ReqType::READ) {
            Ptr<InternalQueue> queue = GetReadRequestQueue();
            NS_ASSERT_MSG(queue, "DramRequestScheduler::EnqueueBatch: get read queue failed");
            queue->Enqueue(item);
            item->GetPacket()->SetLocation(Packet::Location::WBUFFER); // packet buffered in write buffer
        } else if (type == MemorySystem::ReqType::WRITE) {
            Ptr<InternalQueue> queue = GetWriteRequestQueue(rank);
            NS_ASSERT_MSG(queue, "DramRequestScheduler::EnqueueBatch: get write queue failed");
            queue->Enqueue(item);
        } else {
            NS_ASSERT_MSG(false, "DramRequestScheduler::EnqueueBatch: unknown type");
        }
    }

    // set wake flag
    m_needWake = true;

    // std::cout << "schedule one batch" << std::endl;
    // try to schedule;
    schedule_next_batch();
    // Time delay = NanoSeconds(1);
    // Simulator::Schedule(delay, &DramRequestScheduler::schedule_next_batch, this);
}

void
DramRequestScheduler::schedule_next_batch()
{
    NS_LOG_FUNCTION(this);

    // std::cout << "write req depth: " << m_writeRequestQueue.size() << std::endl;
    // std::cout << "read req depth: " << m_readRequestQueue.size() << std::endl;

    MemorySystem::BatchReq batch;
    bool ok = false;
    bool forward = false;

    // schedule read first
    Ptr<InternalQueue> readQueue = GetReadRequestQueue();
    NS_ASSERT_MSG(readQueue, "DramRequestScheduler::EnqueueBatch: get read queue failed");

    Ptr<InternalQueue> writeQueue = nullptr;

    if (!readQueue->IsEmpty()) {
        m_currentType = MemorySystem::READ;
        ok = true;
        
        // make batch
        Ptr<QueueDiscItem> item = readQueue->Peek();
        batch.m_batchId = item->GetPacket()->GetDramBufferId();
        batch.m_type = MemorySystem::READ;

        // check whether read from wbuffer
        if (item->GetPacket()->GetLocation() == Packet::Location::WBUFFER) {
            forward = true;
        } else {
            forward = false;
        }
    } else {
        // schedule write according to the priority
        for (uint32_t rank = 0; rank < GetNWriteRank(); rank++) {
            Ptr<InternalQueue> queue = GetWriteRequestQueue(rank);
            NS_ASSERT_MSG(queue, "DramRequestScheduler::EnqueueBatch: get write queue failed");
            if (!queue->IsEmpty()) {
                // schedule write batch
                Ptr<QueueDiscItem> item = queue->Peek();
                batch.m_batchId = item->GetPacket()->GetDramBufferId();
                batch.m_type = MemorySystem::WRITE;
                writeQueue = queue;
                ok = true;
            }
            if (ok) {
                break;
            }
        }
    }

    // std::cout << "schedule req: " << ((m_currentType == MemorySystem::READ) ? "READ" : "WRITE") << std::endl;

    // send batch request
    if (ok) {
        if (!m_sendRequest.IsNull()) {
            if (m_sendRequest(batch, forward)) {
                // std::cout << "send batch success" << std::endl;
                if (batch.m_type == MemorySystem::ReqType::READ) {
                    // std::cout << "pop out read req" << std::endl;
                    // pop batch packets from read request queue
                    Ptr<QueueDiscItem> item = readQueue->Peek();
                    while (item->GetPacket()->GetDramBufferId() == batch.m_batchId) {
                        readQueue->Dequeue();
                        if (forward) {
                            // cancel write
                            uint32_t rank = item->GetPacket()->GetRank();
                            Ptr<InternalQueue> writeQueue = GetWriteRequestQueue(rank);
                            uint32_t i = 0;
                            uint32_t depth = writeQueue->GetNPackets();
                            while (i < depth) {
                                Ptr<QueueDiscItem> writeItem = writeQueue->Peek();
                                writeQueue->Dequeue();
                                if (writeItem->GetPacket()->GetUid() != item->GetPacket()->GetUid()) {
                                    // re-enqueue to the tail
                                    writeQueue->Enqueue(writeItem);
                                }
                            }
                        } 
                        item = readQueue->Peek();
                    }

                    if (forward) {
                        // mark read done
                        Simulator::ScheduleNow(&m_reqDoneCallback, 
                            batch.m_batchId,
                            MemorySystem::ReqType::READ,
                            true,
                            Simulator::Now().GetNanoSeconds(),
                            Simulator::Now().GetNanoSeconds()
                        );
                        // free write buffer
                        m_freeWriteBuffer(batch);
                    }
                } else if (batch.m_type == MemorySystem::ReqType::WRITE) {
                    // update write buffer
                    // std::cout << "pop out write req" << std::endl;
                    NS_ASSERT_MSG(writeQueue, "DramRequestScheduler::EnqueueBatch: get write queue failed");

                    Ptr<QueueDiscItem> item = writeQueue->Peek();
                    while (item->GetPacket()->GetDramBufferId() == batch.m_batchId) {
                        writeQueue->Dequeue();
                        item = writeQueue->Peek();
                    }

                    m_freeWriteBuffer(batch);
                }
            } else {
                // std::cout << "send batch failed" << std::endl;
            }
        } else {
            NS_ASSERT_MSG(false, "DramRequestScheduler::schedule_next_batch: dram send callback not set");
        }
    }

    bool empty = true;
    if (!readQueue->IsEmpty()) {
        empty = false;
    } else {
        for (uint32_t rank = 0; rank < GetNWriteRank(); rank++) {
            Ptr<InternalQueue> queue = GetWriteRequestQueue(rank);
            NS_ASSERT_MSG(queue, "DramRequestScheduler::EnqueueBatch: get write queue failed");
            if (!queue->IsEmpty()) {
                empty = false;
                break;
            }
        }
    }

    if (empty) {
        // can not send next batch
        m_needWake = false;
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

OffChipBuffer::PacketBundle::PacketBundle()
    : m_writeBufferOccupy(0),
    m_dramBufferOccupy(0)
{
    NS_LOG_FUNCTION(this);
}

TypeId
OffChipBuffer::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OffChipBuffer")
            .SetParent<Object>()
            .SetGroupName("TrafficControl")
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
            .AddTraceSource("WriteBufferWrite",
                            "Write to Write Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferWrite),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WriteBufferRead",
                            "Read from Write Buffer",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferRead),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WriteBufferWriteDone",
                            "Write Buffer Write Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferWriteDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("WriteBufferReadDone",
                            "Write Buffer Read Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWriteBufferReadDone),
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
                            "Dram Write Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferWriteDone),
                            "ns3::OffChipBuffer::TracedCallback")
            .AddTraceSource("DramReadDone",
                            "Dram Read Complete",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramBufferReadDone),
                            "ns3::OffChipBuffer::TracedCallback")
    ;
    
    return tid;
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

    NS_ASSERT_MSG(m_nDramChannel > 0, "OffChipBuffer::DoInitialize: dram channel can not be 0");

    if (GetOffChipBufferPool() == nullptr) {
        // default 2GB dram with 8KB buffer
        // default 2MB on chip buffer
        Ptr<BufferPool> offChipBufferPool = CreateObjectWithAttributes<DramBufferPool>(
            "BufferSize", UintegerValue(DEFAULT_DRAM_BUFFER_SIZE),
            "TotalBufferNum", UintegerValue(DEFAULT_DRAM_BUFFER_NUM)    
        );
        SetOffChipBufferPool(offChipBufferPool);
    }

    if (GetWriteBufferPool() == nullptr) {
        // default 64KB write buffer
        // default 2MB on chip buffer
        Ptr<BufferPool> writeBufferPool = CreateObjectWithAttributes<SramBufferPool>(
            "BufferSize", UintegerValue(DEFAULT_WRITE_BUFFER_SIZE),
            "TotalBufferNum", UintegerValue(DEFAULT_WRITE_BUFFER_NUM)
        );
        SetOffChipBufferPool(writeBufferPool);
    }

    NS_ASSERT_MSG(m_offChipBufferPool, "OffChipBuffer::DoInitialize: dram buffer pool not set");
    NS_ASSERT_MSG(m_writeBufferPool, "OffChipBuffer::DoInitialize: write buffer pool not set");

    m_offChipBufferPool->Initialize();
    m_writeBufferPool->Initialize();

    if (GetDramScheduler() == nullptr) {
        Ptr<DramRequestScheduler> scheduler = CreateObjectWithAttributes<DramRequestScheduler>(
            "WriteRankNum", UintegerValue(OffChipBuffer::DEFAULT_WRITE_RANKS)
        );
        SetDramScheduler(scheduler);
    }

    NS_ASSERT_MSG(m_scheduler, "OffChipBuffer::DoInitialize: dram scheduler not set");
    m_scheduler->Initialize();

    if (GetMemorySystem() == nullptr) {
        // default 2G/1Tbps hbm instance
        Ptr<MemorySystem> memorySystem = CreateObjectWithAttributes<MemorySystem>(
            "DramConfigPath", StringValue(MemorySystem::DEFAULT_DRAM_CONFIG_PATH),
            "DramAtomicOpsize", UintegerValue(MemorySystem::DEFAULT_DRAM_ATOMIC_OPSIZE)
        );
        SetMemorySystem(memorySystem);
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
    NS_LOG_FUNCTION(this << packetBundle.m_writeBufferOccupy << packetBundle.m_dramBufferOccupy);
    std::vector<Ptr<QueueDiscItem>> &items = packetBundle.m_items;
    uint64_t write_buffer_occupy = packetBundle.m_writeBufferOccupy;
    uint64_t dram_buffer_occupy = packetBundle.m_dramBufferOccupy;

    // std::cout << "alloc write buffer" << std::endl;
    // allocate write buffer
    uint64_t write_buffer_id;
    NS_ASSERT_MSG(
        m_writeBufferPool->Alloc(items, write_buffer_occupy, write_buffer_id),
        "OffChipBuffer: Write Buffer Allocate failed"
    );

    m_traceWriteBufferWrite(GetObject<Node>());

    uint64_t write_buffer_size = GetWriteBufferSize();
    m_traceWriteBufferWriteDone(write_buffer_occupy * write_buffer_size);

    // std::cout << "alloc dram buffer" << std::endl;

    // allocate dram buffer
    uint64_t dram_buffer_id;
    NS_ASSERT_MSG(
        m_offChipBufferPool->Alloc(items, dram_buffer_occupy, dram_buffer_id, true),
        "OffChipBuffer: Dram Buffer Allocate failed"
    );

    m_traceDramBufferWrite(GetObject<Node>());

    // std::cout << "send write req to dram scheduler" << std::endl;
    // send write batch to scheduler
    m_scheduler->EnqueueBatch(items, MemorySystem::WRITE);

    // std::cout << "send write req to dram scheduler done" << std::endl;
}

void
OffChipBuffer::Read(PacketBundle &packetBundle)
{
    NS_LOG_FUNCTION(this << packetBundle.m_writeBufferOccupy << packetBundle.m_dramBufferOccupy);
    std::vector<Ptr<QueueDiscItem>> &items = packetBundle.m_items;

    NS_ASSERT_MSG(items.size() > 0, "OffChipBuffer::Read: packet bundle read is empty");

    // std::cout << "read from dram" << std::endl;

    // get dram buffer attribute
    int buffer_id = items[0]->GetPacket()->GetDramBufferId();
    for (Ptr<QueueDiscItem> item : items) {
        NS_ASSERT_MSG(item->GetPacket()->GetDramBufferId() == buffer_id, "OffChipBuffer::Read: buffer should be same in one packed packets");
    }

    // send read batch to scheduler
    m_scheduler->EnqueueBatch(items, MemorySystem::READ);
}

void
OffChipBuffer::SetNDramChannel(uint32_t nDramChannel)
{
    NS_LOG_FUNCTION(this);
    m_nDramChannel = nDramChannel;
}

uint32_t
OffChipBuffer::GetNDramChannel() const
{
    NS_LOG_FUNCTION(this);
    return m_nDramChannel;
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

void
OffChipBuffer::SetDramScheduler(Ptr<DramRequestScheduler> scheduler)
{
    NS_LOG_FUNCTION(this);
    m_scheduler = scheduler;

    m_scheduler->SetReqDoneCallback(MakeCallback(&OffChipBuffer::RequestDone, this));
    m_scheduler->SetSendRequestCallback(MakeCallback(&OffChipBuffer::Send, this));
    m_scheduler->SetFreeWriteBufferCallback(MakeCallback(&OffChipBuffer::FreeWriteBuffer, this));
}

Ptr<DramRequestScheduler>
OffChipBuffer::GetDramScheduler() const
{
    NS_LOG_FUNCTION(this);
    return m_scheduler;
}

bool
OffChipBuffer::Send(MemorySystem::BatchReq& batch, bool forward)
{
    NS_LOG_FUNCTION(this);

    // set address and size
    batch.m_batchSize = m_offChipBufferPool->GetBufferSize();
    batch.m_baseAddr = batch.m_batchId * batch.m_batchSize;

    // check whether read from wbuffer
    if (forward) {
        return true;
    }

    bool ok = m_memorySystem->Send(batch);

    // trace queuing delay
    if (ok) {
        if (batch.m_type == MemorySystem::READ) {
            BufferPool::BufferDescriptor &bd = m_offChipBufferPool->GetAllocatedBuffer(batch.m_batchId);
            for (Ptr<QueueDiscItem> item : bd.m_items) {
                item->GetPacket()->SetQueueEnd(Simulator::Now());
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
            [&]() {
                Ptr<DramRequestScheduler> scheduler = GetDramScheduler();
                NS_ASSERT_MSG(scheduler, "OffChipBuffer::SendDone: can not get scheduler");
                scheduler->schedule_next_batch();
        });
    }
}

void
OffChipBuffer::RequestDone(int bufferId, MemorySystem::ReqType reqType, bool forward, int64_t depart, int64_t arrive)
{
    NS_LOG_FUNCTION(this);

    if (reqType == MemorySystem::ReqType::READ) {
        ReadCallback(bufferId, forward, depart, arrive);
    } else if (reqType == MemorySystem::ReqType::WRITE) {
        WriteCallback(bufferId);
    }
}

void
OffChipBuffer::WriteCallback(int bufferId)
{
    NS_LOG_FUNCTION(this);
    uint64_t write_size = m_memorySystem->GetDramAtomicOpsize();
    
    m_traceDramBufferWriteDone(write_size);
}

void
OffChipBuffer::ReadCallback(int bufferId, bool forward, int64_t depart, int64_t arrive)
{
    NS_LOG_FUNCTION(this);

    std::vector<Ptr<QueueDiscItem>> items;
    uint64_t read_size = m_memorySystem->GetDramAtomicOpsize();

    if (!forward) {
        m_traceDramBufferReadDone(read_size);
    }

    bool ok = m_offChipBufferPool->Free(bufferId, read_size, items);

    if (ok) {
        NS_ASSERT_MSG(items.size() > 0, "OffChipBuffer::ReadCallback: packets in dram buffer should more than one");
        
        // read complete
        m_traceDramBufferRead(GetObject<Node>());

        // callback
        for (auto &item : items) {
            item->GetPacket()->SetArrive(Time(arrive));
            item->GetPacket()->SetDepart(Time(depart));
            m_readComplete(item);
        }
    }
}

void
OffChipBuffer::FreeWriteBuffer(MemorySystem::BatchReq batch) 
{
    NS_LOG_FUNCTION(this);
    int buffer_id = batch.m_batchId;
    uint64_t size = batch.m_batchSize;
    std::vector<Ptr<QueueDiscItem>> items_dram;
    std::vector<Ptr<QueueDiscItem>> items_write_buffer;

    if (m_offChipBufferPool->Free(buffer_id, size, items_dram, true)) {
        // one batch has been send to dram, evict next batch from voq
        uint64_t write_buffer_occupy = 0;
        for (Ptr<QueueDiscItem> item : items_dram) {
            write_buffer_occupy += item->GetPacket()->GetSramBufferOccupy();
        }

        // free write buffer
        int write_buffer_id = items_dram[0]->GetPacket()->GetSramBufferId();
        m_writeBufferPool->Free(write_buffer_id, GetWriteBufferSize(), items_write_buffer);

        m_traceWriteBufferRead(GetObject<Node>());
        
        uint64_t write_buffer_size = GetWriteBufferSize();
        m_traceWriteBufferReadDone(write_buffer_occupy * write_buffer_size);

        uint64_t dram_buffer_size = m_offChipBufferPool->GetBufferSize();
        uint64_t write_buffer_min = dram_buffer_size / write_buffer_size;
        uint64_t write_buffer_remain = m_writeBufferPool->GetNFreeBuffer();
        uint64_t dram_buffer_remain = m_offChipBufferPool->GetNFreeBuffer();
        // evict next batch
        if (!m_evictNextBatch.IsNull() && (write_buffer_remain >= write_buffer_min && dram_buffer_remain >= 1)) {
            // schedule it to the last of event list
            Simulator::ScheduleNow(&OffChipBuffer::m_evictNextBatch, this);
        }

        // dram enqueue
        m_dramEnqueue(items_dram);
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
