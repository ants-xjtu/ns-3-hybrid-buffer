#ifndef EVICTION_CONTROL_H
#define EVICTION_CONTROL_H

#include "ns3/object.h"
#include "ns3/queue-item.h"
#include <cstdint>

namespace ns3 
{

class EvictionControl : public Object
{
  public:
    static TypeId GetTypeId();

    bool CheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted);

    using QID = std::pair<uint32_t, uint32_t>;
    void SetProtectedMap(std::map<QID, bool>& map);
  private:
    virtual bool DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted) = 0;

  protected:
    std::map<QID, bool> m_protectedMap;
};

} // namespace ns3

#endif /* EVICTION_CONTROL_H */