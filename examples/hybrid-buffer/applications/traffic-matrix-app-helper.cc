#include "traffic-matrix-app-helper.h"

#include <iomanip>
#include <sstream>

namespace ns3
{

namespace hb
{

void
InstallUdpMatrixTraffic(StarSimHelper& sim,
                        const TrafficMatrixScenario& scenario,
                        uint32_t pktSize)
{
    for (const auto& epoch : scenario.epochs)
    {
        for (uint32_t src = 0; src < scenario.numPorts; ++src)
        {
            for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
            {
                const double rateGbps = epoch.rateGbps[src][dst];
                if (src == dst || rateGbps <= 0.0)
                {
                    continue;
                }

                std::ostringstream rateStream;
                rateStream << std::fixed << std::setprecision(6) << rateGbps << "Gbps";
                sim.AddFlow(src,
                            dst,
                            epoch.startTime,
                            epoch.stopTime,
                            DataRate(rateStream.str()),
                            0,
                            "ns3::ConstantRandomVariable[Constant=1000]",
                            "ns3::ConstantRandomVariable[Constant=0]",
                            pktSize);
            }
        }
    }
}

} // namespace hb

} // namespace ns3
