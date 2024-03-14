#ifndef HYBRID_BUFFER_FULLMESH_STAR_SIMULATION_HELPER_H
#define HYBRID_BUFFER_FULLMESH_STAR_SIMULATION_HELPER_H

#include "star-sim-helper.h"

#include <unordered_set>

namespace ns3
{

namespace hb
{

class FullmeshStarSimHelper : public StarSimHelper
{
  public:
    FullmeshStarSimHelper(std::string simName, Time start = Seconds(0), Time stop = Seconds(1.2));
    ~FullmeshStarSimHelper() override;
    void CreateTraffic() override;
    void TraceMmu() override;
    void SetUpFullMeshTraffic(std::vector<std::vector<int>>* fullmeshSocket, std::vector<std::vector<int>>* fullmeshWeight);
    void SetUpFullMeshStartTime(std::vector<std::vector<Time>>* fullmeshStartTime);
    void SetUpFullMeshSender(std::vector<std::vector<int>>* fullmeshSender);
    void SetSqNum(uint32_t sqNum);
    void SetPktSize(uint32_t size);
    void Set8Cos();

    void EnableExitOnDrop();
    void SetUpDropCheckStartTime(Time time);
    void AddQueueToCheckDrop(uint32_t port, uint32_t pri, uint32_t queue);
    void CheckQueueDrop(Ptr<const Packet> packet, uint32_t result);
  protected:
    std::vector<std::vector<int>> m_fullmeshSocket;
    std::vector<std::vector<int>> m_fullmeshWeight;
    std::vector<std::vector<Time>> m_fullmeshStartTime;
    std::vector<std::vector<int>> m_fullmeshSender;
    bool m_setStartTime;
    bool m_setSender;
    uint32_t m_sqNum;
    uint32_t m_pktSize;

    bool m_enableExitOnDrop;
    Time m_dropCheckStartTime;
    /// @brief Store queues that should be checked if dropped.
    /// Queue of port i and pri j and queue k is represented by
    /// string "i-j-k"
    std::unordered_set<std::string> m_dropCheckQueues;

    bool m_is8Cos;
};

} // namespace hb

} // namespace ns3
#endif
