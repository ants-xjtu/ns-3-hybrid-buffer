#ifndef HYBRID_BUFFER_RELATIVE_PORT_TRAFFIC_LOADER_H
#define HYBRID_BUFFER_RELATIVE_PORT_TRAFFIC_LOADER_H

#include "ns3/data-rate.h"
#include "ns3/nstime.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

namespace hb
{

// Legacy type names are retained; CSV port columns now identify absolute destinations.
struct RelativePortTrafficEvent
{
    Time time;
    uint64_t bytes;
};

struct RelativePortTrafficFlow
{
    std::vector<RelativePortTrafficEvent> events;
    uint64_t totalBytes = 0;
};

struct RelativePortTrafficScenario
{
    uint32_t numPorts = 0;
    std::vector<std::vector<RelativePortTrafficFlow>> flows;
    std::vector<uint64_t> totalBytesPerSource;
    Time lastEventTime = Seconds(0);
};

RelativePortTrafficScenario LoadRelativePortTrafficScenario(const std::string& csvDir,
                                                            uint32_t numPorts);

Time EstimateRelativePortDrainTime(const RelativePortTrafficScenario& scenario,
                                   DataRate senderLinkRate);

} // namespace hb

} // namespace ns3

#endif
