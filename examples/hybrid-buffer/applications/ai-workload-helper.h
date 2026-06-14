#ifndef HYBRID_BUFFER_AI_WORKLOAD_HELPER_H
#define HYBRID_BUFFER_AI_WORKLOAD_HELPER_H

#include "ai-workload-scenario.h"

#include "ns3/core-module.h"
#include "ns3/ipv4-address.h"
#include "ns3/node-container.h"

#include <string>
#include <functional>
#include <unordered_map>

namespace ns3
{
namespace hb
{

struct AiWorkloadTopologyContext
{
    NodeContainer allNodes;
    std::vector<Ipv4Address> addresses;
    std::unordered_map<uint32_t, uint16_t> sportMap;
    std::unordered_map<uint32_t, uint16_t> dportMap;
    std::string simName;
    uint16_t pg = 0;
    uint32_t window = 0;
    uint64_t rtt = 0;
    Time stopTime = Seconds(0);
    std::function<int32_t(uint32_t, uint32_t, uint16_t, uint16_t, uint16_t)> ecmpSpineResolver;
};

class AiWorkloadHelper
{
  public:
    void SetScenario(const AiWorkloadScenario& scenario);
    void SetConfig(const AiWorkloadConfig& config);
    void SetJctOutputFile(const std::string& path);
    bool HasWorkload() const;
    AiWorkloadScenario ResolveScenario() const;
    void Install(const AiWorkloadTopologyContext& context) const;

  private:
    bool m_hasScenario = false;
    bool m_hasConfig = false;
    AiWorkloadScenario m_scenario;
    AiWorkloadConfig m_config;
    std::string m_jctOutputFile;
};

} // namespace hb
} // namespace ns3

#endif
