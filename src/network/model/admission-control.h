#ifndef ADMISSION_CONTROL_H
#define ADMISSION_CONTROL_H

#include "packet.h"
#include "ns3/object.h"
#include "ns3/node.h"
#include "ns3/queue-item.h"
#include "ns3/traced-callback.h"
#include <functional>

namespace ns3 
{

class AdmissionControl : public Object
{
  public:
    enum AdmissionCheckResult 
    {
      DROP,
      ENQUEUE_SRAM,
      ENQUEUE_DRAM,
    };
  public:
    static TypeId GetTypeId();

    AdmissionCheckResult CheckAdmission(Ptr<QueueDiscItem> item);

    using PacketAdmissionCallback = std::function<void(Ptr<Packet>, AdmissionCheckResult)>;
    void SetPacketAdmissionCallback(PacketAdmissionCallback func);

  private:
    virtual AdmissionCheckResult DoCheckAdmission(Ptr<QueueDiscItem> item);

    Callback<void, Ptr<Packet>, AdmissionCheckResult> m_PacketAdmission;
};

} // namespace ns3

#endif /* ADMISSION_CONTROL_H */