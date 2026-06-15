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

#include "dram-bundle.h"
#include "dram-scheduler.h"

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
#include <deque>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ns3 {

class Packet;
class BufferPool;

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
    struct Stats {
        uint32_t m_nAllocatedWcacheChunck;
        uint32_t m_nAllocatedDramBuffer;

        Stats();
    };
  public:
    static TypeId GetTypeId();

    OffChipBuffer();
    ~OffChipBuffer() override;

    const Stats& GetStats() const;

    void Write(Ptr<QueueDiscItem> item);
    void Read(Ptr<QueueDiscItem> item);

    Ptr<DramBundle> GetDramBundle(uint32_t id);
    Ptr<DramBundle> AllocDramBundle();
    void FreeDramBundle(Ptr<DramBundle> bundle);

    void MapChannelId(Ptr<DramBundle> bundle);

    void SetWcacheChunckSize(uint32_t size);
    uint32_t GetWcacheChunckSize() const;
    
    void SetNTotalWcacheChunck(uint32_t num);
    uint32_t GetNTotalWcacheChunck() const;

    uint32_t GetNFreeWcacheCunck() const;
    uint32_t GetNAllocatedWcacheChunck() const;

    void SetOffChipBufferSize(uint32_t size);
    uint32_t GetOffChipBufferSize() const;

    uint32_t GetNFreeOffChipBuffer() const;
    uint32_t GetNAllocatedOffChipBuffer() const;

    void SetNTotalOffChipBuffer(uint32_t size);
    uint32_t GetNTotalOffChipBuffer() const;

    void SetMemorySystem(Ptr<MemorySystem> memorySystem);
    Ptr<MemorySystem> GetMemorySystem() const;

    void SetDramScheduler(Ptr<DramRequestScheduler> scheduler);
    Ptr<DramRequestScheduler> GetDramScheduler() const;

    bool Send(Ptr<DramRequest> req);

    using EvictCallback = Callback<void>;
    using ReadCompleteCallback = Callback<void, Ptr<QueueDiscItem>>;
    using ThemisReadbackCompleteCallback =
        Callback<void, Ptr<DramBundle>, std::vector<Ptr<QueueDiscItem>>>;

    void SetEvictCallback(EvictCallback evictCallback);
    void SetReadCompleteCallback(ReadCompleteCallback readCompleteCallback);
    void RegisterThemisReadbackBundle(uint32_t bundleId);
    void SetThemisReadbackCompleteCallback(ThemisReadbackCompleteCallback cb);

    uint64_t GetMedianRank();
    uint64_t GetVirtualTime();

    static const inline uint32_t DEFAULT_WCACHE_CHUNCK_NUM = 1L << 6; // 64 wcache chuncks 
    static const inline uint32_t DEFAULT_WCACHE_CHUNCK_SIZE = 1L << 10; // 1KB wcache chunck slots
    static const inline uint32_t DEFAULT_DRAM_BUFFER_NUM = 1L << 18; // 256K dram buffers
    static const inline uint32_t DEFAULT_DRAM_BUFFER_SIZE = 1L << 13; // 8KB
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    void SendDone();
    void RequestDone(FinishedRequest req);

    void FreeWCacheSlots();
    void AllocWCacheSlots(uint32_t num);

    void DramSchedulerEnqueued();
    void DramSchedulerDequeued();

    Ptr<DramRequestScheduler> m_scheduler;
    Ptr<MemorySystem> m_memorySystem;

    uint32_t m_wcacheChunckSize;
    uint32_t m_wcacheChunckNum;

    uint32_t m_dramBufferSize;
    uint32_t m_dramBufferNum;

    Stats m_stats;

    EvictCallback m_evictNextBatch;
    ReadCompleteCallback m_readComplete;
    ThemisReadbackCompleteCallback m_themisReadbackComplete;
    std::unordered_set<uint32_t> m_themisReadbackBundles;

    using FreeBufferPool = std::deque<uint32_t>;
    using AllocatedBufferPool = std::unordered_map<uint32_t, Ptr<DramBundle>>;
    
    FreeBufferPool m_freeDramBundleBuffer; //<! Free buffer pool
    AllocatedBufferPool m_allocatedDramBundleBuffer; //<! Assigned buffers

    // trace buffer usage
    TracedCallback<Ptr<const Node>> m_traceWcacheAlloc;
    TracedCallback<Ptr<const Node>> m_traceWcacheFree;
    TracedCallback<Ptr<const Node>> m_traceDramBufferAlloc;
    TracedCallback<Ptr<const Node>> m_traceDramBufferFree;

    // trace buffer throughput
    TracedCallback<uint64_t> m_traceWcacheWriteDone;
    TracedCallback<uint64_t> m_traceWcacheReadDone;
    TracedCallback<uint64_t> m_traceDramBufferWriteDone;
    TracedCallback<uint64_t> m_traceDramBufferReadDone;

    // trace dram scheduler
    TracedCallback<Ptr<const Node>> m_traceDramSchedulerEnqueue;
    TracedCallback<Ptr<const Node>> m_traceDramSchedulerDequeue;
};
} // namespace ns3

#endif /* OFF_CHIP_BUFFER_H */
