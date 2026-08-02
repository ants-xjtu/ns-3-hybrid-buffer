#include "traffic-manager-config.h"

#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "output-queue-manager.h"
#include "traffic-manager.h"

#include <algorithm>
#include <cctype>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("TrafficManagerConfig");

TrafficManagerConfig::TrafficManagerConfig()
    : nPort(TrafficManager::MAX_PORT_NUM),
      nTrafficClass(TrafficManager::MAX_TC_NUM),
      bufferModel(BufferModel::SRAM_EVICT_DRAM),
      sramBufferSize(OnChipBuffer::DEFAULT_SRAM_BUFFER_SIZE),
      sramBufferNum(OnChipBuffer::DEFAULT_SRAM_BUFFER_NUM),
      dramBufferSize(OffChipBuffer::DEFAULT_DRAM_BUFFER_SIZE),
      dramBufferNum(OffChipBuffer::DEFAULT_DRAM_BUFFER_NUM),
      dramAtomicOpsize(MemorySystem::DEFAULT_DRAM_ATOMIC_OPSIZE),
      dramChannelNum(MemorySystem::DEFAULT_CHANNEL_NUM),
      dramConfigPath(MemorySystem::DEFAULT_DRAM_CONFIG_PATH),
      dramClockPeriod(MemorySystem::DEFAULT_CLOCK_PERIOD),
      wcacheChunckSize(OffChipBuffer::DEFAULT_WCACHE_CHUNCK_SIZE),
      wcacheChunckNum(OffChipBuffer::DEFAULT_WCACHE_CHUNCK_NUM),
      egressBufferSize(OutputQueueManager::DEFAULT_EGRESS_BUFFER_SIZE),
      bmPolicy(TrafficManager::DEFAULT_BM_POLICY),
      admissionPolicy(AdmissionPolicy::SRAM_ONLY),
      dramTriggerMode(DramTriggerMode::REACTIVE),
      bbmWcachePolicy(BbmWcachePolicy::BANDWIDTH_AWARE),
      schedulerHierarchy(ScheduleHierarchy::DEFAULT)
{
    NS_LOG_FUNCTION(this);
}

void
TrafficManagerConfig::Print(std::ostream& os) const
{
    NS_LOG_FUNCTION(this);

    os << std::endl
       << "Router Config: " << std::endl
       << "Port: " << nPort << std::endl
       << "TrafficClass: " << nTrafficClass << std::endl
       << "Buffer Model: " << ToString(bufferModel) << std::endl
       << "Sram Buffer Size: " << sramBufferSize << std::endl
       << "Sram Buffer Num: " << sramBufferNum << std::endl
       << "Dram Buffer Size: " << dramBufferSize << std::endl
       << "Dram Buffer Num: " << dramBufferNum << std::endl
       << "Dram Atomic Opsize: " << dramAtomicOpsize << std::endl
       << "Dram Channel Num: " << dramChannelNum << std::endl
       << "Dram Clock Period: " << dramClockPeriod << std::endl
       << "WCache Chunck Size: " << wcacheChunckSize << std::endl
       << "WCache Chunck Num: " << wcacheChunckNum << std::endl
       << "Dram Atomic Op Size: " << dramAtomicOpsize << std::endl
       << "Dram Config Path " << dramConfigPath << std::endl
       << "Prefetch Buffer Size: " << egressBufferSize << std::endl
       << "BM Policy: " << ToString(bmPolicy) << std::endl
       << "Admission Policy: " << ToString(admissionPolicy) << std::endl
       << "DRAM Trigger: "
       << (dramTriggerMode == DramTriggerMode::PROACTIVE ? "Proactive-1MiB" : "Reactive-DT")
       << std::endl
       << "BBM WCache Policy: "
       << (bbmWcachePolicy == BbmWcachePolicy::BANDWIDTH_AWARE ? "Bandwidth-Aware" : "FIFO")
       << std::endl
       << "Scheduler Hierarchy: " << ToString(schedulerHierarchy) << std::endl;

    os << std::endl;
}

void
TrafficManagerConfig::CheckValid()
{
    if (bmPolicy == BufferManagerPolicy::THEMIS)
    {
        NS_ASSERT_MSG(bufferModel == BufferModel::DRAM_DIRECT,
                      "TrafficManagerConfig::CheckValid: THEMIS currently requires DRAM_DIRECT");
        NS_ASSERT_MSG(
            admissionPolicy == AdmissionPolicy::HYBRID,
            "TrafficManagerConfig::CheckValid: THEMIS currently requires HYBRID admission");
    }

    if (bufferModel == BufferModel::SRAM_EVICT_DRAM || bufferModel == BufferModel::SRAM_ONLY)
    {
        NS_ASSERT_MSG(admissionPolicy == AdmissionPolicy::SRAM_ONLY,
                      "TrafficManagerConfig::CheckValid: admission and buffer model mismatch");
    }

    NS_ASSERT_MSG(dramChannelNum * wcacheChunckSize == dramBufferSize,
                  "TrafficManagerConfig::CheckValid: wcache slots mismatch dram buffer");
}

bool
TrafficManagerConfig::ConfigureDtVariant(const std::string& name)
{
    std::string variant = name;
    std::transform(variant.begin(), variant.end(), variant.begin(), [](unsigned char c) {
        return std::tolower(c);
    });

    if (variant != "dt-evict" && variant != "dt-spill" && variant != "dt-bandwidth-aware" &&
        variant != "dt-proactive")
    {
        return false;
    }

    bmPolicy = BufferManagerPolicy::DT;
    bufferModel = BufferModel::SRAM_EVICT_DRAM;
    admissionPolicy = AdmissionPolicy::SRAM_ONLY;
    dramTriggerMode = DramTriggerMode::REACTIVE;
    bbmWcachePolicy = BbmWcachePolicy::FIFO;

    if (variant == "dt-spill")
    {
        bufferModel = BufferModel::DRAM_DIRECT;
        admissionPolicy = AdmissionPolicy::HYBRID;
    }
    else if (variant == "dt-bandwidth-aware")
    {
        bmPolicy = BufferManagerPolicy::DT_BANDWIDTH_AWARE;
        bbmWcachePolicy = BbmWcachePolicy::BANDWIDTH_AWARE;
    }
    else if (variant == "dt-proactive")
    {
        dramTriggerMode = DramTriggerMode::PROACTIVE;
    }

    return true;
}

bool
TrafficManagerConfig::ConfigureBbmVariant(const std::string& name)
{
    std::string variant = name;
    std::transform(variant.begin(), variant.end(), variant.begin(), [](unsigned char c) {
        return std::tolower(c);
    });

    const bool isBandwidthAgnostic =
        variant == "bbm-bandwidth-agnostic" || variant == "bbm-no-bandwidth";
    if (variant != "bbm" && variant != "bbm-reactive" && variant != "bbm-pushout" &&
        !isBandwidthAgnostic)
    {
        return false;
    }

    bmPolicy = BufferManagerPolicy::BANDWIDTH_AWARE;
    bufferModel = BufferModel::DRAM_DIRECT;
    admissionPolicy = AdmissionPolicy::HYBRID;
    dramTriggerMode = DramTriggerMode::PROACTIVE;
    bbmWcachePolicy = BbmWcachePolicy::BANDWIDTH_AWARE;

    if (variant == "bbm-reactive")
    {
        dramTriggerMode = DramTriggerMode::REACTIVE;
    }
    else if (variant == "bbm-pushout")
    {
        bufferModel = BufferModel::SRAM_EVICT_DRAM;
        admissionPolicy = AdmissionPolicy::SRAM_ONLY;
    }
    else if (isBandwidthAgnostic)
    {
        bbmWcachePolicy = BbmWcachePolicy::FIFO;
    }

    return true;
}

bool
TrafficManagerConfig::UsesOffChipBuffer() const
{
    return bufferModel != BufferModel::SRAM_ONLY;
}

std::string
TrafficManagerConfig::ToString(TrafficManagerConfig::BufferManagerPolicy policy)
{
    switch (policy)
    {
    case (TrafficManagerConfig::BufferManagerPolicy::DT):
        return "DT";
    case (TrafficManagerConfig::BufferManagerPolicy::DT_BANDWIDTH_AWARE):
        return "DT-Bandwidth-Aware";
    case (TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE):
        return "BBM";
    case (TrafficManagerConfig::BufferManagerPolicy::OCCAMY):
        return "Occamy";
    case (TrafficManagerConfig::BufferManagerPolicy::PUSHOUT):
        return "Pushout";
    case (TrafficManagerConfig::BufferManagerPolicy::THEMIS):
        return "Themis";
    default:
        return "Unknown";
    }
}

std::string
TrafficManagerConfig::ToString(TrafficManagerConfig::AdmissionPolicy policy)
{
    switch (policy)
    {
    case (TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY):
        return "Sram-Only";
    case (TrafficManagerConfig::AdmissionPolicy::HYBRID):
        return "Sram-Dram";
    default:
        return "None";
    }
}

std::string
TrafficManagerConfig::ToString(TrafficManagerConfig::BufferModel type)
{
    switch (type)
    {
    case (TrafficManagerConfig::BufferModel::SRAM_ONLY):
        return "Sram-Only";
    case (TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM):
        return "Sram-2-Dram";
    case (TrafficManagerConfig::BufferModel::DRAM_DIRECT):
        return "Dram-Direct";
    default:
        return "Unknown";
    }
}

std::string
TrafficManagerConfig::ToString(ScheduleHierarchy type)
{
    switch (type)
    {
    case ScheduleHierarchy::DEFAULT:
        return "Default";
    case ScheduleHierarchy::TC8:
        return "8-tc";
    default:
        return "Unknown";
    }
}

} // namespace ns3
