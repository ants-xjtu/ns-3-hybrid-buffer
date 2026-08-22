#ifndef PROACTIVE_EVICTION_THRESHOLD_H
#define PROACTIVE_EVICTION_THRESHOLD_H

#include <cstdint>

namespace ns3
{

uint64_t CalculateProactiveEvictThreshold(uint64_t lowThreshold,
                                          uint64_t highThreshold,
                                          uint32_t encodedWeight);

double CalculateProactiveDTEvictAlpha(uint32_t encodedWeight);

} // namespace ns3

#endif /* PROACTIVE_EVICTION_THRESHOLD_H */
