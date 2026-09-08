#include "traffic-manager-config.h"

#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "output-queue-manager.h"
#include "traffic-manager.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <regex>
#include <stdexcept>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("TrafficManagerConfig");

namespace
{

bool
ParseThemisAlpha(const std::string& encoded, double& value)
{
    std::string decimal = encoded;
    const std::size_t decimalMarker = decimal.find('p');
    if (decimalMarker != std::string::npos)
    {
        decimal[decimalMarker] = '.';
    }

    try
    {
        std::size_t parsedLength = 0;
        const double parsedValue = std::stod(decimal, &parsedLength);
        if (parsedLength != decimal.size() || !std::isfinite(parsedValue) || parsedValue <= 0.0)
        {
            return false;
        }
        value = parsedValue;
        return true;
    }
    catch (const std::invalid_argument&)
    {
        return false;
    }
    catch (const std::out_of_range&)
    {
        return false;
    }
}

} // namespace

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
      wcachePolicy(WcachePolicy::FIFO),
      enablePerVoqBandwidthWeight(false),
      themisVariant(ThemisVariant::LEGACY),
      themisPortwiseSwapOutAlpha(4.0),
      themisPortwiseSwapInAlpha(0.125),
      schedulerHierarchy(ScheduleHierarchy::DEFAULT)
{
    NS_LOG_FUNCTION(this);
}

uint64_t
TrafficManagerConfig::GetEgressBufferSizeWithCredit(uint64_t configuredSize) const
{
    NS_ASSERT_MSG(configuredSize <= std::numeric_limits<uint64_t>::max() - dramBufferSize,
                  "TrafficManagerConfig::GetEgressBufferSizeWithCredit: size overflow");
    return configuredSize + dramBufferSize;
}

uint64_t
TrafficManagerConfig::GetEgressBufferSize(uint32_t port) const
{
    NS_ASSERT_MSG(port < nPort, "TrafficManagerConfig::GetEgressBufferSize: port out of range");
    if (!egressBufferSizePerPort.empty())
    {
        NS_ASSERT_MSG(egressBufferSizePerPort.size() == nPort,
                      "TrafficManagerConfig::GetEgressBufferSize: per-port size count mismatch");
        return GetEgressBufferSizeWithCredit(egressBufferSizePerPort[port]);
    }
    return GetEgressBufferSizeWithCredit(egressBufferSize);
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
       << (dramTriggerMode == DramTriggerMode::PROACTIVE ? "Proactive-Step-DT" : "Reactive-DT")
       << std::endl
       << "WCache Policy: "
       << (wcachePolicy == WcachePolicy::BANDWIDTH_AWARE ? "Bandwidth-Aware" : "FIFO") << std::endl
       << "Per-VOQ Bandwidth Weight: " << (enablePerVoqBandwidthWeight ? "Enabled" : "Disabled")
       << std::endl
       << "Themis Variant: " << (themisVariant == ThemisVariant::PORTWISE ? "Portwise" : "Legacy")
       << std::endl
       << "Themis Portwise Swap-Out Alpha: " << themisPortwiseSwapOutAlpha << std::endl
       << "Themis Portwise Swap-In Alpha: " << themisPortwiseSwapInAlpha << std::endl
       << "Scheduler Hierarchy: " << ToString(schedulerHierarchy) << std::endl;

    os << std::endl;
}

void
TrafficManagerConfig::CheckValid()
{
    NS_ASSERT_MSG(egressBufferSize > 0,
                  "TrafficManagerConfig::CheckValid: egress buffer size must be positive");
    GetEgressBufferSizeWithCredit(egressBufferSize);
    NS_ASSERT_MSG(egressBufferSizePerPort.empty() || egressBufferSizePerPort.size() == nPort,
                  "TrafficManagerConfig::CheckValid: per-port egress buffer size count mismatch");
    for (uint64_t size : egressBufferSizePerPort)
    {
        NS_ASSERT_MSG(
            size > 0,
            "TrafficManagerConfig::CheckValid: per-port egress buffer size must be positive");
        GetEgressBufferSizeWithCredit(size);
    }

    if (bmPolicy == BufferManagerPolicy::THEMIS && themisVariant == ThemisVariant::PORTWISE)
    {
        NS_ASSERT_MSG(
            themisPortwiseSwapOutAlpha > themisPortwiseSwapInAlpha,
            "TrafficManagerConfig::CheckValid: Themis swap-out alpha must exceed swap-in alpha");
    }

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

    if (variant == "dt-evict")
    {
        variant = "dt";
    }

    if (variant != "dt" && variant != "dt-spill" && variant != "dt-bandwidth-aware" &&
        variant != "dt-proactive")
    {
        return false;
    }

    bmPolicy = BufferManagerPolicy::DT;
    bufferModel = BufferModel::SRAM_EVICT_DRAM;
    admissionPolicy = AdmissionPolicy::SRAM_ONLY;
    dramTriggerMode = DramTriggerMode::REACTIVE;
    wcachePolicy = WcachePolicy::FIFO;
    enablePerVoqBandwidthWeight = false;

    if (variant == "dt-spill")
    {
        bufferModel = BufferModel::DRAM_DIRECT;
        admissionPolicy = AdmissionPolicy::HYBRID;
    }
    else if (variant == "dt-bandwidth-aware")
    {
        wcachePolicy = WcachePolicy::BANDWIDTH_AWARE;
        enablePerVoqBandwidthWeight = true;
    }
    else if (variant == "dt-proactive")
    {
        dramTriggerMode = DramTriggerMode::PROACTIVE;
        enablePerVoqBandwidthWeight = true;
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
    wcachePolicy = WcachePolicy::BANDWIDTH_AWARE;
    enablePerVoqBandwidthWeight = true;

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
        wcachePolicy = WcachePolicy::FIFO;
    }

    return true;
}

bool
TrafficManagerConfig::ConfigureThemisVariant(const std::string& name)
{
    std::string variant = name;
    std::transform(variant.begin(), variant.end(), variant.begin(), [](unsigned char c) {
        return std::tolower(c);
    });

    if (variant == "themis")
    {
        bmPolicy = BufferManagerPolicy::THEMIS;
        bufferModel = BufferModel::DRAM_DIRECT;
        admissionPolicy = AdmissionPolicy::HYBRID;
        themisVariant = ThemisVariant::LEGACY;
        return true;
    }

    static const std::regex themisSbmPattern(
        R"(^themis-sbm-o([0-9]+(?:p[0-9]+)?)-i([0-9]+(?:p[0-9]+)?)$)");
    std::smatch match;
    if (!std::regex_match(variant, match, themisSbmPattern))
    {
        return false;
    }

    double swapOutAlpha = 0.0;
    double swapInAlpha = 0.0;
    if (!ParseThemisAlpha(match[1].str(), swapOutAlpha) ||
        !ParseThemisAlpha(match[2].str(), swapInAlpha) || swapInAlpha >= swapOutAlpha)
    {
        return false;
    }

    bmPolicy = BufferManagerPolicy::THEMIS;
    bufferModel = BufferModel::DRAM_DIRECT;
    admissionPolicy = AdmissionPolicy::HYBRID;
    themisVariant = ThemisVariant::PORTWISE;
    themisPortwiseSwapOutAlpha = swapOutAlpha;
    themisPortwiseSwapInAlpha = swapInAlpha;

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
