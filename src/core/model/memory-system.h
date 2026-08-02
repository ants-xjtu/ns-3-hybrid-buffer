#ifndef MEMORY_SYSTEM_H
#define MEMORY_SYSTEM_H

#include "nstime.h"
#include "type-id.h"
#include "callback.h"
#include "object.h"

#include "base/request.h"
#include "base/base.h"
#include "frontend/frontend.h"
#include "memory_system/memory_system.h"

#include "ns3/object.h"
#include "ns3/nstime.h"

#include <cstdint>
#include <string>
#include <sys/types.h>

namespace ns3
{

class DramRequest : public SimpleRefCount<DramRequest>
{
  public:
    enum Type {
      READ,
      WRITE
    };

    DramRequest();
    ~DramRequest();

    void SetType(Type type);
    Type GetType() const;

    void SetBufferId(uint32_t id);
    uint32_t GetBufferId() const;

    void SetChannelId(uint32_t id);
    uint32_t GetChannelId() const;
    
    void SetSize(uint32_t size);
    uint32_t GetSize() const;

    void SetBaseAddr(uint64_t addr);
    uint64_t GetBaseAddr() const;

    void SetRank(uint64_t rank);
    uint64_t GetRank() const;

    void SetEnqueueSequence(uint64_t sequence);
    uint64_t GetEnqueueSequence() const;

    void MarkLastChunck();
    bool IsLastChucnk() const;
  private:
    Type m_type;
    
    uint32_t m_bufferId;
    uint32_t m_channelId;
    uint32_t m_batchSize;
    uint64_t m_baseAddr;

    uint64_t m_rank;
    uint64_t m_enqueueSequence;

    bool m_lastChunck;
};

struct DramRequestComparator
{
    bool operator()(Ptr<DramRequest> a, Ptr<DramRequest> b) const
    {
        if (a->GetRank() != b->GetRank())
        {
            return a->GetRank() > b->GetRank();
        }
        return a->GetEnqueueSequence() > b->GetEnqueueSequence();
    }
};

class TxnQueue : public Object
{
  public:
    static TypeId GetTypeId();

    TxnQueue();
    ~TxnQueue();

    void SetMaxQueueSize(uint32_t size);
    uint32_t GetMaxQueueSize() const;

    uint32_t GetCurrentQueueSize() const;

    void NotifyReqEnqueue();
    void NotifyReqDequeue();
  private:
    void ReqEnqueued();
    void ReqDequeued();

    uint32_t m_maxQueueSize;
    uint32_t m_currentQueueSize;
};

class TxnQueueInterface : public Object
{
  public:
    static TypeId GetTypeId();

    TxnQueueInterface();
    ~TxnQueueInterface();

    void SetNTxnQueues(uint32_t nTxnQueues);
    uint32_t GetNTxnQueues() const;

    void SetTxnQueue(Ptr<TxnQueue> queue, std::size_t i);
    Ptr<TxnQueue> GetTxnQueue(std::size_t i) const;
  protected:
    void DoInitialize() override;
  private:
    uint32_t m_nTxnQueues;

    std::vector<Ptr<TxnQueue>> m_txnQueues;
};

struct FinishedRequest {
    uint32_t bufferId;
    uint32_t size;
    DramRequest::Type type;
    bool reqForward;
    Time startTime;
    Time finishTime;
};

class MemorySystem : public Object 
{
  public:
    static TypeId GetTypeId();

    MemorySystem();
    ~MemorySystem();

    void SetConfig(const std::string& config_path);
    const std::string& GetConfig() const;

    bool Send(Ptr<DramRequest> req);

    void Tick();

    void Finalize();

    void SetClockPeriod(Time period);
    Time GetClockPeriod() const;

    uint64_t GetNCK() const;
    Time GetCurrentTime() const;

    void SetDramAtomicOpsize(uint64_t size);
    uint64_t GetDramAtomicOpsize() const;

    using ReqSendCallback = Callback<void>;
    void SetReqSendCallback(ReqSendCallback reqSendCallback);

    using ReqDoneCallback = Callback<void, FinishedRequest>;
    void SetReqDoneCallback(ReqDoneCallback reqDoneCallback);

    void SetTxnQueueInterface(Ptr<TxnQueueInterface> txnQueueInterface);
    Ptr<TxnQueueInterface> GetTxnQueueInterface() const;

    void SetDramBatchSize(uint32_t size);
    uint32_t GetDramBatchSize() const;

    void SetNDramChannel(uint32_t size);
    uint32_t GetNDramChannel() const;

    static const inline uint32_t DEFAULT_DRAM_ATOMIC_OPSIZE = 32; // 32B
    static const inline std::string DEFAULT_DRAM_CONFIG_PATH = "switch_HBM_config.yaml";
    static const inline uint32_t DEFAULT_MAX_TXN_QUEUE_SIZE = 64;
    static const inline uint32_t DEFAULT_CHANNEL_NUM = 8; // 8 dram channels
    static const inline Time DEFAULT_CLOCK_PERIOD = NanoSeconds(1);
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void TryWakeup();
    void RequestFinished(Ramulator::Request req);

    Ramulator::IMemorySystem* m_memorySystem; //<! Ptr to memory system of HBM 
    Ramulator::IFrontEnd* m_frontEnd;

    // callback
    ReqSendCallback m_reqSendCallback;
    ReqDoneCallback m_reqDoneCallback;
 
    uint32_t m_dramAtomicOpSize = 32; //<! one atomic operation data size is 32B 
    uint32_t m_batchSize; // batch size (reqs) per channel
    uint32_t m_nDramChannel;
    Time m_clockPeriod;

    std::string m_config;

    Ptr<TxnQueueInterface> m_txnQueueInterface;
};

}

#endif /* MEMORY_SYSTEM_H */
