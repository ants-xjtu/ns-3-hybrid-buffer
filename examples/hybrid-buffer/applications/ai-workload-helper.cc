#include "ai-workload-helper.h"

#include "ai-workload-generator.h"
#include "ai-workload-tracker.h"

#include "ns3/abort.h"

namespace ns3
{
namespace hb
{

namespace
{

std::string
BuildFlowOutputFileFromJctPath(const std::string& jctOutputFile, const std::string& simName)
{
    const std::string filename = "ai-flows-" + simName + ".csv";
    const std::size_t slash = jctOutputFile.find_last_of('/');
    if (slash == std::string::npos)
    {
        return filename;
    }
    return jctOutputFile.substr(0, slash + 1) + filename;
}

} // namespace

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
    const std::string flowOutputFile =
        BuildFlowOutputFileFromJctPath(jctOutputFile, context.simName);
    WorkloadTracker::GetInstance().InstallScenario(scenario, context);
    WorkloadTracker::GetInstance().SetJctOutputFile(jctOutputFile);
    WorkloadTracker::GetInstance().SetFlowOutputFile(flowOutputFile);
    WorkloadTracker::GetInstance().StartFirstRound();
}

} // namespace hb
} // namespace ns3
