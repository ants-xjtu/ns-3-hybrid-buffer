#ifndef HYBRID_BUFFER_AI_WORKLOAD_GENERATOR_H
#define HYBRID_BUFFER_AI_WORKLOAD_GENERATOR_H

#include "ai-workload-scenario.h"

namespace ns3
{
namespace hb
{

AiWorkloadScenario GenerateAiWorkloadScenario(const AiWorkloadConfig& config);

} // namespace hb
} // namespace ns3

#endif
