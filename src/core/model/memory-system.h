#ifndef MEMORY_SYSTEM_H
#define MEMORY_SYSTEM_H

#include "base/request.h"
#include "callback.h"
#include "object.h"
#include "ramulator/src/base/base.h"
#include "ramulator/src/frontend/frontend.h"
#include "ramulator/src/memory_system/memory_system.h"
#include "type-id.h"

#include "ns3/object.h"
#include "ns3/nstime.h"
#include <cstdint>
#include <string>
#include <sys/types.h>

namespace ns3
{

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

class MemorySystem : public Object 
{
  public:
    enum ReqType {
      READ,
      WRITE
    };

    struct BatchReq {
      int m_batchId;
      ReqType m_type;
      uint64_t m_baseAddr;
      uint64_t m_batchSize;

      BatchReq();
    };
  public:
    static TypeId GetTypeId();

    MemorySystem();
    ~MemorySystem();

    void SetConfig(const std::string& config_path);
    const std::string& GetConfig() const;

    bool Send(BatchReq &batch);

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

    using ReqDoneCallback = Callback<void, int, uint64_t, ReqType, bool, int64_t, int64_t>;
    void SetReqDoneCallback(ReqDoneCallback reqDoneCallback);

    void SetTxnQueueInterface(Ptr<TxnQueueInterface> txnQueueInterface);
    Ptr<TxnQueueInterface> GetTxnQueueInterface() const;

    void SetDramBatchSize(uint64_t size);
    uint64_t GetDramBatchSize() const;

    void SetNDramChannel(uint32_t size);
    uint32_t GetNDramChannel() const;

    static const inline uint32_t DEFAULT_DRAM_ATOMIC_OPSIZE = 32; // 32B
    static const inline std::string DEFAULT_DRAM_CONFIG_PATH = "switch_HBM_config.yaml";
    static const inline uint32_t DEFAULT_MAX_TXN_QUEUE_SIZE = 64;
    static const inline uint32_t DEFAULT_BATCH_SIZE = 32;
    static const inline uint32_t DEFAULT_CHANNEL_NUM = 8; // 8 dram channels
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
