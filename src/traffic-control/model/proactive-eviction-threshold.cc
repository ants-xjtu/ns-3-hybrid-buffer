#include "proactive-eviction-threshold.h"

#include "ns3/abort.h"

namespace ns3
{

uint64_t
CalculateProactiveEvictThreshold(uint64_t lowThreshold,
                                 uint64_t highThreshold,
                                 uint32_t encodedWeight)
{
    NS_ABORT_MSG_IF(highThreshold < lowThreshold,
                    "Proactive eviction high threshold must not be below low threshold");

    const uint64_t thresholdRange = highThreshold - lowThreshold;

    // An uninitialized weight and the saturated maximum do not trigger early eviction.
    if (encodedWeight == 0 || encodedWeight >= 256)
    {
        return highThreshold;
    }
    if (encodedWeight < 16)
    {
        return lowThreshold;
    }
    if (encodedWeight < 32)
    {
        return lowThreshold + (thresholdRange >> 3);
    }
    if (encodedWeight < 64)
    {
        return lowThreshold + (thresholdRange >> 2);
    }
    if (encodedWeight < 128)
    {
        return lowThreshold + (thresholdRange >> 1);
    }

    return highThreshold - (thresholdRange >> 3);
}

double
CalculateProactiveDTEvictAlpha(uint32_t encodedWeight)
{
    if (encodedWeight >= 16 && encodedWeight < 32)
    {
        return 1.0 / 4;
    }
    if (encodedWeight < 96 && encodedWeight >= 32)
    {
        return 1.0 / 2;
    }
    // if (encodedWeight < 72 && encodedWeight >= 40)
    // {
    //     return 1.0 / 2;
    // }

    // The highest class and any uninitialized/out-of-range value use the least aggressive
    // proactive DT threshold.
    return 1.0;
}

} // namespace ns3
