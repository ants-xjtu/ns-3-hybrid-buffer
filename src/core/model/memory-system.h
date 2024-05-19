#ifndef MEMORY_SYSTEM_H
#define MEMORY_SYSTEM_H

#include <ramulator/src/base/base.h>
#include <ramulator/src/base/config.h>
#include <ramulator/src/base/request.h>
#include <ramulator/src/frontend/frontend.h>
#include <ramulator/src/memory_system/memory_system.h>

#include "ns3/object.h"

namespace ns3
{

/* ... */
class MemorySystem : public Object 
{
  public:
    static TypeId GetTypeId();
    ~MemorySystem();

    MemorySystem();

    void Setup(const std::string& config_path);
    
    void Send(int req_type_id, uint64_t addr, int source_id, std::function<void(Ramulator::Request&)> callback);

    void Tick();

    void Finalize();

    int GetClockRatio();

    float GetTCK();

    uint64_t GetNCK();

    uint64_t GetCurrentTime();

    std::vector<size_t> GetRowReadMissTimes() const { 
        NS_LOG_FUNCTION(this);
        return m_memorySystem->get_row_read_miss_times();
    }

    std::vector<size_t> GetRowReadAccessTimes() const {
        NS_LOG_FUNCTION(this);
        return m_memorySystem->get_row_read_access_times();
    }

    std::vector<size_t> GetRowWriteMissTimes() const {
        NS_LOG_FUNCTION(this);
        return m_memorySystem->get_row_write_miss_times();
    }

    std::vector<size_t> GetRowWriteAccessTimes() const {
        NS_LOG_FUNCTION(this);
        return m_memorySystem->get_row_write_access_times();
    }
  private:
    Ramulator::IMemorySystem* m_memorySystem; //<! Ptr to memory system of HBM 
    Ramulator::IFrontEnd* m_frontEnd;
};

}

#endif /* MEMORY_SYSTEM_H */
