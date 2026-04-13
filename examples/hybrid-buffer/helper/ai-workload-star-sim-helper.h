#ifndef HYBRID_BUFFER_AI_WORKLOAD_STAR_SIM_HELPER_H
#define HYBRID_BUFFER_AI_WORKLOAD_STAR_SIM_HELPER_H

#include "../applications/ai-workload-helper.h"

#include "star-sim-helper.h"

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <vector>

namespace ns3
{
namespace hb
{

class AiWorkloadStarSimHelper : public StarSimHelper
{
  public:
    AiWorkloadStarSimHelper(std::string simName,
                            Time start = Seconds(0),
                            Time stop = Seconds(1));
    ~AiWorkloadStarSimHelper() override;

    void CreateTopology() override;
    void PopulateRoutingTables() override;
    void CreateTraffic() override;
    void SetupHostQueueDisc() override;
    void SetupRouterQueueDisc() override;
    void SetupRouterPacketFilter() override;

    void SetAiWorkloadConfig(const AiWorkloadConfig& config);
    void SetAiWorkloadScenario(const AiWorkloadScenario& scenario);
    void SetAiWorkloadJctOutputFile(const std::string& path);
    void SetRdmaWindow(uint32_t windowBytes);
    void SetRdmaInitialRate(const DataRate& initialRate);

    uint32_t GetResolvedRdmaWindowForTest(uint64_t requestedWindowBytes);

  private:
    void InstallRdmaHostStack();
    void PopulateRdmaRoutingTables();
    void EnsureRdmaFctTracing();
    void TraceRdmaFlowCompletion(Ptr<RdmaQueuePair> qp);
    uint32_t ResolveRdmaWindow(uint64_t requestedWindowBytes);

    bool m_enableAiWorkload;
    DataRate m_rdmaInitialRate;
    uint32_t m_rdmaWindow;
    uint16_t m_rdmaDefaultPg;
    Time m_rdmaDefaultBaseRtt;
    Time m_rdmaDefaultStopTime;
    Ptr<OutputStreamWrapper> m_rdmaFctTraceStream;
    std::vector<bool> m_rdmaFctTraceConnected;
    std::vector<bool> m_aiWorkloadTraceConnected;
    AiWorkloadHelper m_aiWorkloadHelper;
};

} // namespace hb
} // namespace ns3

#endif
