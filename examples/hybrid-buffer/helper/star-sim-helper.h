#ifndef HYBRID_BUFFER_STAR_SIMULATION_HELPER_H
#define HYBRID_BUFFER_STAR_SIMULATION_HELPER_H

#include "star-sim-base.h"

namespace ns3
{

namespace hb
{

class StarSimHelper : public StarSimBase
{
  public:
    StarSimHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelper() override;

    void ConfigTraffic() override
    {
        ConfigTraffic(10 << 20);
    }

    void ConfigTraffic(uint64_t flowSize);
    void CreateTraffic() override;

    void SetupRouterPacketFilter() override;
    void SetupRouterPacketFilter8COS(); // classify flow into 8 clos
    void SetupRouterPacketFilterDefault(); // all flow to clos 4
  private:
    void SetupDefaultTraffic();
};
} // namespace hb

} // namespace ns3

#endif
