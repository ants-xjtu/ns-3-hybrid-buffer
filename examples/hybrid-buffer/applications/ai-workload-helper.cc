#include "ai-workload-helper.h"

#include "ai-workload-generator.h"
#include "ai-workload-tracker.h"

#include "ns3/abort.h"

namespace ns3
{
namespace hb
{

void
AiWorkloadHelper::SetScenario(const AiWorkloadScenario& scenario)
{
    ValidateAiWorkloadScenario(scenario);
    m_scenario = scenario;
    m_hasScenario = true;
    m_hasConfig = false;
}

void
AiWorkloadHelper::SetConfig(const AiWorkloadConfig& config)
{
    m_config = config;
    m_hasConfig = true;
    m_hasScenario = false;
}

void
AiWorkloadHelper::SetJctOutputFile(const std::string& path)
{
    m_jctOutputFile = path;
}

bool
AiWorkloadHelper::HasWorkload() const
{
    return m_hasScenario || m_hasConfig;
}

AiWorkloadScenario
AiWorkloadHelper::ResolveScenario() const
{
    NS_ABORT_MSG_IF(!HasWorkload(), "AI workload helper requires either config or scenario");
    return m_hasScenario ? m_scenario : GenerateAiWorkloadScenario(m_config);
}

void
AiWorkloadHelper::Install(const AiWorkloadTopologyContext& context) const
{
    const AiWorkloadScenario scenario = ResolveScenario();
    const std::string jctOutputFile =
        !m_jctOutputFile.empty() ? m_jctOutputFile : ("ai-jct-" + context.simName + ".csv");
    WorkloadTracker::GetInstance().InstallScenario(scenario, context);
    WorkloadTracker::GetInstance().SetJctOutputFile(jctOutputFile);
    WorkloadTracker::GetInstance().StartFirstRound();
}

} // namespace hb
} // namespace ns3
