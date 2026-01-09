#ifndef MEMORY_SYSTEM_H
#define MEMORY_SYSTEM_H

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

    bool Send(BatchReq &batch);

    void Tick();

    void Finalize();

    int GetClockRatio() const;

    float GetTCK() const;

    uint64_t GetNCK() const;

    Time GetCurrentTime() const;

    void SetDramAtomicOpsize(uint64_t size);

    uint64_t GetDramAtomicOpsize() const;

    std::vector<size_t> GetRowReadMissTimes() const;

    std::vector<size_t> GetRowReadAccessTimes() const;

    std::vector<size_t> GetRowWriteMissTimes() const;

    std::vector<size_t> GetRowWriteAccessTimes() const;

    void SetReqSendCallback(Callback<void, int> reqSendCallback);

    void SetReqDoneCallback(Callback<void, int, ReqType> reqDoneCallback);

    static const inline uint32_t DEFAULT_DRAM_ATOMIC_OPSIZE = 32; // 32B
    static const inline std::string DEFAULT_DRAM_CONFIG_PATH = "switch_HBM_confiG.yaml";
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void sendRequestDone(int controlId);
    void RequestFinished(int sourceId, int typeId);

    Ramulator::IMemorySystem* m_memorySystem; //<! Ptr to memory system of HBM 
    Ramulator::IFrontEnd* m_frontEnd;

    // callback
    Callback<void, int> m_reqSendCallback;
    Callback<void, int, ReqType> m_reqDoneCallback;
 
    uint32_t m_dramAtomicOpSize = 32; //<! one atomic operation data size is 32B 

    std::string m_config;
};

}

#endif /* MEMORY_SYSTEM_H */
