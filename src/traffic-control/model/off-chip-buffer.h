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

#ifndef OFF_CHIP_BUFFER_H
#define OFF_CHIP_BUFFER_H

#include "buffer-pool.h"

#include "ns3/node.h"
#include "ns3/callback.h"
#include "ns3/data-rate.h"
#include "ns3/event-id.h"
#include "ns3/nstime.h"
#include "ns3/ptr.h"
#include "ns3/traced-callback.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/memory-system.h"

#include <cstdint>
#include <sys/stat.h>
#include <vector>

namespace ns3 {

class Packet;
class BufferPool;

class DramRequestScheduler : public Object
{
  public:
    struct Stats 
    {
        uint64_t nTotalReceivedWriteBytes;
        uint64_t nTotalReceivedWritePackets;
        
        uint64_t nTotalReceivedReadBytes;
        uint64_t nTotalReceivedReadPackets;

        uint64_t nTotalIssuedWriteBytes;
        uint64_t nTotalIssuedWritePackets;

        uint64_t nTotalCanceledWriteBytes;
        uint64_t nTotalCanceledWritePackets;

        uint64_t nTotalIssuedReadBytes;
        uint64_t nTotalIssuedReadPackets;

        uint64_t nTotalForwardReadBytes;
        uint64_t nTotalForwardReadPackets;

        Stats();

        uint64_t GetNTotalReceivedWriteBytes() const;
        uint64_t GetNTotalReceivedWritePackets() const;

        uint64_t GetNTotalReceivedReadBytes() const;
        uint64_t GetNTotalReceivedReadPackets() const;

        uint64_t GetNTotalIssuedWriteBytes() const;
        uint64_t GetNTotalIssuedWritePackets() const;

        uint64_t GetNTotalCanceledWriteBytes() const;
        uint64_t GetNTotalCanceledWritePackets() const;

        uint64_t GetNTotalIssuedReadBytes() const;
        uint64_t GetNTotalIssuedReadPackets() const;

        uint64_t GetNTotalForwardReadBytes() const;
        uint64_t GetNTotalForwardReadPackets() const;
    };

    DramRequestScheduler();
    ~DramRequestScheduler();

    static TypeId GetTypeId();

    void EnqueueBatch(std::vector<Ptr<QueueDiscItem>>& items, MemorySystem::ReqType type);
    void ScheduleNextBatch();

    using SendCallback = Callback<bool, MemorySystem::BatchReq&, bool>;
    using FreeWriteBufferCallback = Callback<bool, MemorySystem::BatchReq>;
    using ReqDoneCallback = Callback<void, int, uint64_t, MemorySystem::ReqType, bool, int64_t, int64_t>;
    void SetSendRequestCallback(SendCallback sendRequest);
    void SetFreeWriteBufferCallback(FreeWriteBufferCallback freeWriteBuffer);
    void SetReqDoneCallback(ReqDoneCallback reqDoneCallback);

    bool NeedWake() const;

    using InternalQueue = Queue<QueueDiscItem>;
    void SetReadRequestQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetReadRequestQueue() const;

    void SetWriteRequestQueue(Ptr<InternalQueue> queue);
    Ptr<InternalQueue> GetWriteRequestQueue() const;

    uint64_t GetMinRank() const;

    const Stats& GetStats() const;
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    MemorySystem::ReqType m_currentType;

    bool m_needWake;

    // request queue
    Ptr<InternalQueue> m_readQueue;
    Ptr<InternalQueue> m_writeQueue;

    uint64_t m_minRank;

    Stats m_stats;

    // callback
    SendCallback m_sendRequest;
    FreeWriteBufferCallback m_freeWriteBuffer;
    ReqDoneCallback m_reqDoneCallback;

    TracedCallback<> m_tracedEnqueue;
    TracedCallback<> m_tracedDequeue;
};

/**
*
* \ingroup point-to-point
*
* \brief An off chip memory model.
*
* - About OffChipBuffer Model Architecture:
* Simple schematic of typical hybrid off chip buffer model.
*
*      -----------------------------------
*      | Off-Chip-Buffer Model           |
*      |              -----------------  |
*      |             |                 | |
*      |  ------     | off-chip buffer | |
*      | |wcache|____|     (DRAM)      | |
*      | |______|    |                 | |
*      |             |_________________| |
*      -----------------------------------
*
* When it comes to write the data to the Off-Chip-Buffer.
* The data flow simple schematic should be as below:
*
*      -----------------------------------
*      | Off-Chip-Buffer Model           |
*      |              -----------------  |
*      |             |                 | |
* packe|t ------     | off-chip buffer | |
* -----|>|wcache|--->|     (DRAM)      | |
*      | |______|    |                 | |
*      |             |_________________| |
*      -----------------------------------
*
* The data goes into wcache (SRAM), before it goes into DRAM(HBM).
*
* When it comes to read the data from the Off-Chip-Buffer.
* The data flow simple schematic should be as below:
*
*      -----------------------------------
*      | Off-Chip-Buffer Model           |
*      |  ----                           |
*      | |Map |_________________         |
* -----|-|    |Check if in DRAM?|        |
*      | |____|                 ↓        |
*      | in|wcache?   -----------------  |
*      |   ↓         |                 | |
*      |  ------     | off-chip buffer | |
* <----|-|wcache|    |     (DRAM)      | |
*      | |______|    |                 | |
* <----|-------------|_________________| |
*      -----------------------------------
*
* If there is an Ask for fetching the data from Off-Chip-Buffer
* Model. The model first check the packet map to find out where
* the packet is(Wcache or DRAM). And then extract the data from
* the data place, the reading overhead should be different.
*
* - About DRAM/HBM Working Simulation Model:
* Compared with the network speed and the processing speed of the
* switch chip, the W/R speed of HBM is very slow. To prevent the
* slowest part of the system from slowing down the system speed.
* Asynchronous communication should be used between the switch and
* HBM. And To greatly improve the processing power and enhance
* the flexibility of W/R ability. The HBM W/R share a same engine
* and channel, and if there both request in Write and Read come in
* the same time, the engine can only choose one to satisfy, and the
* other one may need to be rescheduled to be finished.
*
* The detailed Working Model of OffChipBuffer in:
* https://comet-cross-085.notion.site/How-did-we-design-OffChipBuffer-9149cd91d2af48b78569be1eaed2c2d4
*/
class OffChipBuffer : public Object 
{
  public:
    struct PacketBundle 
    {
      std::vector<Ptr<QueueDiscItem>> m_items;
      uint64_t m_writeBufferOccupy;
      uint64_t m_dramBufferOccupy;

      PacketBundle();
    };
  public:
    static TypeId GetTypeId();

    OffChipBuffer();
    ~OffChipBuffer() override;

    void Write(PacketBundle &packetBundle);
    void Read(PacketBundle &packetBundle);

    uint64_t GetWriteBufferSize() const;
    uint64_t GetNFreeWriteBuffer() const;
    uint64_t GetNAllocatedWriteBuffer() const;

    uint64_t GetOffChipBufferSize() const;
    uint64_t GetNFreeOffChipBuffer() const;
    uint64_t GetNAllocatedOffChipBuffer() const;

    void SetOffChipBufferPool(Ptr<BufferPool> offChipBufferPool);
    Ptr<BufferPool> GetOffChipBufferPool() const;

    void SetWriteBufferPool(Ptr<BufferPool> writeBufferPool);
    Ptr<BufferPool> GetWriteBufferPool() const;

    void SetMemorySystem(Ptr<MemorySystem> memorySystem);
    Ptr<MemorySystem> GetMemorySystem() const;

    void SetDramScheduler(Ptr<DramRequestScheduler> scheduler);
    Ptr<DramRequestScheduler> GetDramScheduler() const;

    bool Send(MemorySystem::BatchReq& batch, bool forward);

    using EvictCallback = Callback<void>;
    using DramEnqueueCallback = Callback<void, std::vector<Ptr<QueueDiscItem>>&>;
    using ReadCompleteCallback = Callback<void, Ptr<QueueDiscItem>>;

    void SetEvictCallback(EvictCallback evictCallback);
    void SetDramEnqueueCallback(DramEnqueueCallback dramEnqueueCallback);
    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
  
    static const inline uint64_t DEFAULT_WRITE_BUFFER_NUM = 1L << 7; // 128 write buffers
    static const inline uint64_t DEFAULT_WRITE_BUFFER_SIZE = 1L << 9; // 512B
    static const inline uint64_t DEFAULT_DRAM_BUFFER_NUM = 1L << 18; // 256K dram buffers
    static const inline uint64_t DEFAULT_DRAM_BUFFER_SIZE = 1L << 13; // 8KB
    static const inline uint64_t DEFAULT_WRITE_RANKS = 1;
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    void SendDone();
    void RequestDone(int bufferId, uint64_t size, MemorySystem::ReqType, bool forward, int64_t depart, int64_t arrive);

    void ReadCallback(int bufferId, uint64_t size, bool forward, int64_t depart, int64_t arrive);
    void WriteCallback(int bufferId, uint64_t size);

    void FreeWriteBuffer(MemorySystem::BatchReq batch);

    void DramSchedulerEnqueued();
    void DramSchedulerDequeued();

    Ptr<BufferPool> m_offChipBufferPool; //<! Ptr to buffer pool which the OffChipBuffer attach to.
    Ptr<BufferPool> m_writeBufferPool;
    Ptr<DramRequestScheduler> m_scheduler;
    Ptr<MemorySystem> m_memorySystem;

    DramEnqueueCallback m_dramEnqueue;
    EvictCallback m_evictNextBatch;
    ReadCompleteCallback m_readComplete;
    
    // trace buffer usage
    TracedCallback<Ptr<const Node>> m_traceWriteBufferWrite;
    TracedCallback<Ptr<const Node>> m_traceWriteBufferRead;
    TracedCallback<uint64_t> m_traceWriteBufferWriteDone;
    TracedCallback<uint64_t> m_traceWriteBufferReadDone;
    TracedCallback<Ptr<const Node>> m_traceDramBufferWrite;
    TracedCallback<Ptr<const Node>> m_traceDramBufferRead;
    TracedCallback<uint64_t> m_traceDramBufferWriteDone;
    TracedCallback<uint64_t> m_traceDramBufferReadDone;

    TracedCallback<Ptr<const Node>> m_traceDramSchedulerEnqueue;
    TracedCallback<Ptr<const Node>> m_traceDramSchedulerDequeue;
};
} // namespace ns3

#endif /* OFF_CHIP_BUFFER_H */
