#ifndef MEMORY_SYSTEM_H
#define MEMORY_SYSTEM_H

#include "base/request.h"
#include "callback.h"
#include "ramulator/src/base/base.h"
#include "ramulator/src/frontend/frontend.h"
#include "ramulator/src/memory_system/memory_system.h"

#include "ns3/object.h"
#include "ns3/nstime.h"
#include <cstdint>
#include <string>
#include <sys/types.h>

namespace ns3
{

/* ... */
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
    };
  public:
    static TypeId GetTypeId();

    MemorySystem();
    ~MemorySystem();

    void SetConfig(const std::string& config_path);
    const std::string& GetConfig() const;

    bool Send(BatchReq &batch, uint32_t channelId);

    void Tick();

    void Finalize();

    int GetClockRatio() const;

    float GetTCK() const;

    uint64_t GetNCK() const;

    Time GetCurrentTime() const;

    void SetDramAtomicOpsize(uint64_t size);

    uint64_t GetDramAtomicOpsize() const;

    using ReqSendCallback = Callback<void, int>;
    void SetReqSendCallback(ReqSendCallback reqSendCallback);

    using ReqDoneCallback = Callback<void, int, ReqType, bool, int64_t, int64_t>;
    void SetReqDoneCallback(ReqDoneCallback reqDoneCallback);

    static const inline uint32_t DEFAULT_DRAM_ATOMIC_OPSIZE = 32; // 32B
    static const inline std::string DEFAULT_DRAM_CONFIG_PATH = "switch_HBM_config.yaml";
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void sendRequestDone(int controlId);
    void RequestFinished(Ramulator::Request req);

    Ramulator::IMemorySystem* m_memorySystem; //<! Ptr to memory system of HBM 
    Ramulator::IFrontEnd* m_frontEnd;

    // callback
    ReqSendCallback m_reqSendCallback;
    ReqDoneCallback m_reqDoneCallback;
 
    uint32_t m_dramAtomicOpSize = 32; //<! one atomic operation data size is 32B 

    std::string m_config;
};

}

#endif /* MEMORY_SYSTEM_H */
