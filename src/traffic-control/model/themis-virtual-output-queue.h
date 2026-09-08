#ifndef THEMIS_VIRTUAL_OUTPUT_QUEUE_H
#define THEMIS_VIRTUAL_OUTPUT_QUEUE_H

#include "virtual-output-queue.h"

#include "ns3/callback.h"

namespace ns3
{

class ThemisVirtualOutputQueue : public VirtualOutputQueue
{
  public:
    using HeadBundleReadRequestCallback = Callback<bool, Ptr<QueueDiscItem>>;

    static TypeId GetTypeId();

    ThemisVirtualOutputQueue();
    ~ThemisVirtualOutputQueue() override;

    void SetHeadBundleReadRequestCallback(HeadBundleReadRequestCallback cb);
    double GetSramHitRate() const override;

  protected:
    void DoDispose() override;

  private:
    bool CheckConfig() override;
    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    bool DoDequeue(uint32_t& credit, std::vector<Ptr<QueueDiscItem>>& items) override;
    bool DoEvict(uint32_t chunckSize,
                 uint32_t maxChunckNum,
                 std::vector<Ptr<QueueDiscItem>>& items) override;

    HeadBundleReadRequestCallback m_headBundleReadRequest;
    Ptr<QueueDiscItem> m_pendingDramHead;
};

} // namespace ns3

#endif /* THEMIS_VIRTUAL_OUTPUT_QUEUE_H */
