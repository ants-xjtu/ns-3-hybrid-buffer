#ifndef TRAFFIC_MANAGER_CONFIG_H
#define TRAFFIC_MANAGER_CONFIG_H

#include "ns3/memory-system.h"
#include "ns3/net-device.h"
#include "ns3/node.h"
#include "ns3/nstime.h"
#include "ns3/ptr.h"
#include "ns3/queue-size.h"
#include "ns3/traced-callback.h"
#include "ns3/traced-value.h"

#include <cstdint>
#include <vector>

namespace ns3
{

struct TrafficManagerConfig
{
    enum class BufferManagerPolicy
    {
        DT,
        BANDWIDTH_AWARE,
        OCCAMY,
        PUSHOUT,
        THEMIS,
        NONE
    };

    enum class BufferModel
    {
        SRAM_ONLY,       // only OCB architecture
        SRAM_EVICT_DRAM, // sram-2-dram-evict architecture
        DRAM_DIRECT      // dram-spillover-directly architecture
    };

    enum class ScheduleHierarchy
    {
        DEFAULT,
        TC8,
    };

    enum class AdmissionPolicy
    {
        SRAM_ONLY,
        HYBRID
    };

    enum class DramTriggerMode
    {
        PROACTIVE,
        REACTIVE,
    };

    enum class WcachePolicy
    {
        BANDWIDTH_AWARE,
        FIFO,
    };

    enum class ThemisVariant
    {
        LEGACY,
        PORTWISE,
    };

    static std::string ToString(TrafficManagerConfig::BufferManagerPolicy policy);
    static std::string ToString(TrafficManagerConfig::AdmissionPolicy policy);
    static std::string ToString(TrafficManagerConfig::BufferModel model);
    static std::string ToString(TrafficManagerConfig::ScheduleHierarchy type);

    // used to configure attribute
    // traffic manager
    uint32_t nPort;
    uint32_t nTrafficClass;
    // buffer model
    BufferModel bufferModel;
    // sram buffer
    uint32_t sramBufferSize;
    uint32_t sramBufferNum;
    // dram buffer
    uint32_t dramBufferSize;
    uint32_t dramBufferNum;
    uint32_t dramAtomicOpsize;
    uint32_t dramChannelNum;
    std::string dramConfigPath;
    Time dramClockPeriod;
    // wcache
    uint32_t wcacheChunckSize;
    uint32_t wcacheChunckNum;
    // configured egress capacity; the installed size also includes one DRAM-sized credit
    uint64_t egressBufferSize;
    std::vector<uint64_t> egressBufferSizePerPort;
    // bm
    BufferManagerPolicy bmPolicy;
    AdmissionPolicy admissionPolicy;
    DramTriggerMode dramTriggerMode;
    WcachePolicy wcachePolicy;
    // Calculate a bandwidth-derived weight for each VOQ independently of WCache placement.
    bool enablePerVoqBandwidthWeight;
    ThemisVariant themisVariant;
    double themisPortwiseSwapOutAlpha;
    double themisPortwiseSwapInAlpha;
    // qos
    ScheduleHierarchy schedulerHierarchy;

    // when voq is protected, it cannot be put into dram
    std::vector<std::pair<uint32_t, uint32_t>> m_protectedMap;

    TrafficManagerConfig();

    uint64_t GetEgressBufferSizeWithCredit(uint64_t configuredSize) const;
    uint64_t GetEgressBufferSize(uint32_t port) const;

    void Print(std::ostream& os) const;

    void CheckValid();

    bool ConfigureDtVariant(const std::string& name);

    bool ConfigureBbmVariant(const std::string& name);

    bool ConfigureThemisVariant(const std::string& name);

    bool UsesOffChipBuffer() const;
};

} // namespace ns3

#endif
