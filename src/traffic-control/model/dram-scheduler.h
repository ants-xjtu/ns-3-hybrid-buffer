#ifndef DRAM_SCHEDULER_H
#define DRAM_SCHEDULER_H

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
#include <queue>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace ns3 {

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
    };

    DramRequestScheduler();
    ~DramRequestScheduler();

    static TypeId GetTypeId();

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

    void EnqueueReq(Ptr<DramRequest> req);
    bool ScheduleNextReq();
    void Schedule();

    using SendCallback = Callback<bool, Ptr<DramRequest>>;
    using FreeWriteBufferCallback = Callback<void>;
    using ReqDoneCallback = Callback<void, FinishedRequest>;
    void SetSendRequestCallback(SendCallback sendRequest);
    void SetFreeWriteBufferCallback(FreeWriteBufferCallback freeWriteBuffer);
    void SetReqDoneCallback(ReqDoneCallback reqDoneCallback);

    bool NeedWake() const;

    uint64_t GetVirtualTime() const;
    uint64_t GetMedianRank() const;

    const Stats& GetStats() const;
  protected:
    void DoInitialize() override;
    void DoDispose() override;
  private:
    Ptr<DramRequest> m_lastSchduledReq;

    bool m_needWake;

    // request queue
    std::deque<Ptr<DramRequest>> m_readQueue;
    std::priority_queue<Ptr<DramRequest>, std::vector<Ptr<DramRequest>>, DramRequestComparator> m_writeQueue;

    std::vector<uint64_t> m_rankList;
    uint64_t m_virtualTime; // last dequeued rank
    uint64_t m_nextEnqueueSequence;

    Stats m_stats;

    std::map<std::pair<uint32_t, uint32_t>, bool> m_addrMap;

    // callback
    SendCallback m_sendRequest;
    FreeWriteBufferCallback m_freeWriteBuffer;
    ReqDoneCallback m_reqDoneCallback;

    TracedCallback<> m_tracedEnqueue;
    TracedCallback<> m_tracedDequeue;
};

}

#endif /* DRAM_SCHEDULER_H */