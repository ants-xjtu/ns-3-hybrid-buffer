/*
 * Copyright (c) 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "ns3/bandwidth-aware-admission-control.h"
#include "ns3/bandwidth-aware-eviction-control.h"
#include "ns3/dram-bundle.h"
#include "ns3/dram-scheduler.h"
#include "ns3/mac48-address.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/on-chip-buffer.h"
#include "ns3/packet.h"
#include "ns3/queue-item.h"
#include "ns3/test.h"
#include "ns3/traffic-manager-config.h"
#include "ns3/traffic-manager.h"
#include "ns3/unified-virtual-output-queue.h"
#include "ns3/virtual-output-queue-manager.h"

#include <vector>

using namespace ns3;

namespace
{

int
ToInt(VirtualOutputQueue::State state)
{
    return static_cast<int>(state);
}

class BandwidthAwareControlTestItem : public QueueDiscItem
{
  public:
    explicit BandwidthAwareControlTestItem(Ptr<Packet> packet)
        : QueueDiscItem(packet, Mac48Address(), 0)
    {
    }

    void AddHeader() override
    {
    }

    bool Mark() override
    {
        return false;
    }
};

class BandwidthAwareControlFixture
{
  public:
    explicit BandwidthAwareControlFixture(
        TrafficManagerConfig::DramTriggerMode trigger =
            TrafficManagerConfig::DramTriggerMode::PROACTIVE,
        TrafficManagerConfig::WcachePolicy wcachePolicy = TrafficManagerConfig::WcachePolicy::FIFO,
        bool enablePerVoqBandwidthWeight = false)
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 1;
        config.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        config.sramBufferSize = 256;
        config.sramBufferNum = 20;
        config.wcacheChunckSize = 1024;
        config.wcacheChunckNum = 32;
        config.dramBufferSize = 8192;
        config.dramBufferNum = 8;
        config.dramTriggerMode = trigger;
        config.wcachePolicy = wcachePolicy;
        config.enablePerVoqBandwidthWeight = enablePerVoqBandwidthWeight;

        m_tm = CreateObject<TrafficManager>();
        m_tm->SetConfig(config);
        m_tm->SetNPort(config.nPort);
        m_tm->SetNTrafficClass(config.nTrafficClass);
        m_tm->SetPriorityDTEvictAlpha(0, 2.0);
        m_tm->SetPriorityDTDropAlpha(0, 4.0);

        m_onChipBuffer = CreateObject<OnChipBuffer>();
        m_onChipBuffer->SetOnChipBufferSize(config.sramBufferSize);
        m_onChipBuffer->SetNTotalOnChipBuffer(config.sramBufferNum);
        m_tm->SetOnChipBuffer(m_onChipBuffer);

        m_offChipBuffer = CreateObject<OffChipBuffer>();
        m_offChipBuffer->SetWcacheChunckSize(config.wcacheChunckSize);
        m_offChipBuffer->SetNTotalWcacheChunck(config.wcacheChunckNum);
        m_offChipBuffer->SetOffChipBufferSize(config.dramBufferSize);
        m_offChipBuffer->SetNTotalOffChipBuffer(config.dramBufferNum);
        m_scheduler = CreateObject<DramRequestScheduler>();
        m_offChipBuffer->SetDramScheduler(m_scheduler);
        m_tm->SetOffChipBuffer(m_offChipBuffer);

        m_voqManager = CreateObject<VirtualOutputQueueManager>();
        m_voqManager->SetNVOQ(config.nPort * config.nTrafficClass);
        for (uint32_t i = 0; i < m_voqManager->GetNVOQ(); ++i)
        {
            Ptr<UnifiedVirtualOutputQueue> voq = CreateObject<UnifiedVirtualOutputQueue>();
            voq->SetId(i);
            m_voqManager->AddInternalQueue(voq);
        }
        m_voqManager->Initialize();
        m_tm->SetVOQManager(m_voqManager);

        m_admission = CreateObject<BandwidthAwareAdmissionControl>();
        m_tm->SetAdmissionControl(m_admission);

        m_eviction = CreateObject<BandwidthAwareEvictionControl>();
        m_tm->SetEvictionControl(m_eviction);

        m_tm->AggregateObject(m_onChipBuffer);
        m_tm->AggregateObject(m_offChipBuffer);
        m_tm->AggregateObject(m_voqManager);
        m_tm->AggregateObject(m_admission);
        m_tm->AggregateObject(m_eviction);
    }

    Ptr<QueueDiscItem> CreateItem(uint32_t size, uint32_t port = 0, uint32_t tc = 0) const
    {
        Ptr<Packet> packet = Create<Packet>(size);
        packet->SetTmDstPort(port);
        packet->SetTmTrafficClass(tc);
        return Create<BandwidthAwareControlTestItem>(packet);
    }

    void PreloadSram(uint32_t size, uint32_t sramBufferOccupy, uint32_t port = 0, uint32_t tc = 0)
    {
        Ptr<QueueDiscItem> item = CreateItem(size, port, tc);
        item->GetPacket()->SetSramBufferOccupy(sramBufferOccupy);
        m_onChipBuffer->Write(item);
        m_voqManager->Enqueue(item, m_tm->MapVOQId(port, tc));
    }

    void SetState(VirtualOutputQueue::State state, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetState(m_tm->MapVOQId(port, tc), state);
    }

    VirtualOutputQueue::State GetState(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetState(m_tm->MapVOQId(port, tc));
    }

    void SetEvictHighTh(uint64_t highTh, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetEvictHighTh(m_tm->MapVOQId(port, tc), highTh);
    }

    void SetEvictLowTh(uint64_t lowTh, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetEvictLowTh(m_tm->MapVOQId(port, tc), lowTh);
    }

    void SetSramOnly(bool flag, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetSramOnlyFlag(m_tm->MapVOQId(port, tc), flag);
    }

    void SetPriorityDTEvictAlpha(double alpha, uint32_t tc = 0)
    {
        m_tm->SetPriorityDTEvictAlpha(tc, alpha);
    }

    void SetStep(uint32_t step, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetStep(m_tm->MapVOQId(port, tc), step);
    }

    uint32_t GetStep(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetStep(m_tm->MapVOQId(port, tc));
    }

    void SetWeightUpdateTh(uint64_t threshold)
    {
        m_eviction->SetUpdateThreshold(threshold);
    }

    uint64_t GetPeriodArrivalBytes(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetNPeriodArrivalBytes(m_tm->MapVOQId(port, tc));
    }

    uint64_t GetPeriodDequeuedBytes(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetNPeriodDequeudBytes(m_tm->MapVOQId(port, tc));
    }

    void Dequeue(uint32_t credit, uint32_t port = 0, uint32_t tc = 0)
    {
        std::vector<Ptr<QueueDiscItem>> items;
        uint32_t remainingCredit = credit;
        const uint32_t id = m_tm->MapVOQId(port, tc);
        bool success = m_voqManager->GetInternalQueue(id)->Dequeue(remainingCredit, items);
        NS_ASSERT_MSG(success && !items.empty(),
                      "BandwidthAwareControlFixture::Dequeue: expected a dequeued item");
    }

    void SetOpenDramBundle(uint32_t wcacheChunckOccupy,
                           uint64_t rank = 0,
                           uint32_t port = 0,
                           uint32_t tc = 0)
    {
        Ptr<DramBundle> bundle = m_offChipBuffer->AllocDramBundle();
        bundle->SetWcacheChunckOccupy(wcacheChunckOccupy);
        bundle->SetRank(rank);
        m_voqManager->SetDramBundle(m_tm->MapVOQId(port, tc), bundle);
    }

    void ExhaustFreeDramBundles()
    {
        while (m_offChipBuffer->GetNFreeOffChipBuffer() > 0)
        {
            m_offChipBuffer->AllocDramBundle();
        }
    }

    Ptr<BandwidthAwareAdmissionControl> GetAdmission() const
    {
        return m_admission;
    }

    Ptr<BandwidthAwareEvictionControl> GetEviction() const
    {
        return m_eviction;
    }

  private:
    Ptr<TrafficManager> m_tm;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<OffChipBuffer> m_offChipBuffer;
    Ptr<DramRequestScheduler> m_scheduler;
    Ptr<VirtualOutputQueueManager> m_voqManager;
    Ptr<BandwidthAwareAdmissionControl> m_admission;
    Ptr<BandwidthAwareEvictionControl> m_eviction;
};

class BandwidthAwareEvictionUsesDtEvictThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareEvictionUsesDtEvictThresholdTestCase()
        : TestCase("Bandwidth-aware eviction enters congestion when SRAM occupancy exceeds DT "
                   "evict threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::REACTIVE);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(11 * 256, 11);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Bandwidth-aware eviction should use DT evict alpha to enter congestion");
    }
};

class BandwidthAwareReactiveTriggerRequiresQueueAboveLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareReactiveTriggerRequiresQueueAboveLowThresholdTestCase()
        : TestCase("Bandwidth-aware reactive trigger requires queue bytes above the low "
                   "threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::REACTIVE);
        constexpr uint32_t lowThreshold = 10 * 256;
        fixture.SetEvictLowTh(lowThreshold);
        fixture.PreloadSram(lowThreshold, 10);

        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::STABLE),
            "Reactive mode must remain stable when queue bytes equal the low threshold");

        fixture.PreloadSram(1, 1);
        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Reactive mode should enter congestion only after queue bytes exceed the low "
            "threshold");
    }
};

class BandwidthAwareEvictionKeepsStableAtEqualThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareEvictionKeepsStableAtEqualThresholdTestCase()
        : TestCase("Bandwidth-aware eviction keeps queues stable when SRAM occupancy equals the DT "
                   "evict threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::REACTIVE);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(10 * 256, 10);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Bandwidth-aware eviction should require SRAM occupancy to be "
                              "strictly greater than the DT evict threshold");
    }
};

class BandwidthAwareProactiveUninitializedStepUsesDefaultDtThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareProactiveUninitializedStepUsesDefaultDtThresholdTestCase()
        : TestCase("Bandwidth-aware proactive uninitialized step uses the default DT threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::PROACTIVE);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(10 * 256, 10);

        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Uninitialized step must remain stable at the default DT threshold");

        fixture.PreloadSram(1, 1);
        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Uninitialized step must enter congestion above the default DT threshold");
    }
};

class BandwidthAwareProactiveTriggerRequiresQueueAboveLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareProactiveTriggerRequiresQueueAboveLowThresholdTestCase()
        : TestCase("Bandwidth-aware proactive trigger requires queue bytes above the low "
                   "threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::PROACTIVE);
        constexpr uint32_t lowThreshold = 1 << 20;
        fixture.SetEvictLowTh(lowThreshold);
        fixture.PreloadSram(lowThreshold, 11);

        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::STABLE),
            "Proactive mode must remain stable when queue bytes equal the low threshold");

        fixture.PreloadSram(1, 1);
        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Proactive mode should enter congestion only after queue bytes exceed the low "
            "threshold");
    }
};

class BandwidthAwareProactiveTriggerUsesEvictionClassesTestCase : public TestCase
{
  public:
    BandwidthAwareProactiveTriggerUsesEvictionClassesTestCase()
        : TestCase("Bandwidth-aware proactive trigger uses step-based eviction classes")
    {
    }

  private:
    void DoRun() override
    {
        struct EvictionClass
        {
            uint32_t step;
            uint32_t stableOccupancy;
        };

        // With 20 SRAM units, these occupancies are the largest stable integer values for
        // DT alphas 1/8, 1/4, 1/2, and 1. Adding one unit crosses each class threshold.
        constexpr EvictionClass cases[] = {
            {16, 2},
            {31, 2},
            {32, 4},
            {63, 4},
            {64, 6},
            {127, 6},
            {128, 10},
            {255, 10},
        };

        for (const auto& test : cases)
        {
            BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::PROACTIVE);
            fixture.SetEvictLowTh(1);
            fixture.SetStep(test.step);

            fixture.PreloadSram(1024, test.stableOccupancy);
            fixture.GetEviction()->CheckEviction();
            NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                                  ToInt(VirtualOutputQueue::State::STABLE),
                                  "Proactive mode must remain stable at the class DT threshold");

            fixture.PreloadSram(1, 1);
            fixture.GetEviction()->CheckEviction();
            NS_TEST_ASSERT_MSG_EQ(
                ToInt(fixture.GetState()),
                ToInt(VirtualOutputQueue::State::CONGEST),
                "Proactive mode must enter congestion above the class DT threshold");
        }
    }
};

class BandwidthAwarePerVoqBandwidthWeightIsIndependentOfWcachePolicyTestCase : public TestCase
{
  public:
    BandwidthAwarePerVoqBandwidthWeightIsIndependentOfWcachePolicyTestCase()
        : TestCase("Per-VOQ bandwidth weight calculation is independent of WCache policy")
    {
    }

  private:
    void DoRun() override
    {
        constexpr uint32_t lowThreshold = 512;
        constexpr uint32_t highThreshold = 2048;
        constexpr uint32_t updateThreshold = 1024;

        auto populatePeriod = [&](BandwidthAwareControlFixture& fixture) {
            fixture.SetEvictLowTh(lowThreshold);
            fixture.SetEvictHighTh(highThreshold);
            fixture.SetWeightUpdateTh(updateThreshold);
            fixture.PreloadSram(1024, 4);
            fixture.PreloadSram(1024, 4);
            fixture.Dequeue(1024);

            NS_TEST_ASSERT_MSG_EQ(fixture.GetPeriodArrivalBytes(),
                                  2048u,
                                  "Fixture should account periodic arrivals");
            NS_TEST_ASSERT_MSG_EQ(fixture.GetPeriodDequeuedBytes(),
                                  1024u,
                                  "Fixture should account periodic dequeues");
        };

        BandwidthAwareControlFixture fifoFixture(TrafficManagerConfig::DramTriggerMode::PROACTIVE,
                                                 TrafficManagerConfig::WcachePolicy::FIFO,
                                                 true);
        populatePeriod(fifoFixture);
        fifoFixture.GetEviction()->CheckEviction();

        // diff == WeightUpdateTh maps to step 16, whose threshold is the low bucket
        // (low + one eighth of the low/high range), below High.
        NS_TEST_ASSERT_MSG_EQ(fifoFixture.GetStep(),
                              16u,
                              "Enabled per-VOQ bandwidth weight should update under FIFO WCache");
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fifoFixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Enabled per-VOQ bandwidth weight should trigger the low proactive threshold");
        NS_TEST_ASSERT_MSG_EQ(fifoFixture.GetPeriodArrivalBytes(),
                              0u,
                              "A completed weight update should clear periodic arrivals");
        NS_TEST_ASSERT_MSG_EQ(fifoFixture.GetPeriodDequeuedBytes(),
                              0u,
                              "A completed weight update should clear periodic dequeues");

        BandwidthAwareControlFixture disabledFixture(
            TrafficManagerConfig::DramTriggerMode::PROACTIVE,
            TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE,
            false);
        populatePeriod(disabledFixture);
        disabledFixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(disabledFixture.GetStep(),
                              0u,
                              "Disabled per-VOQ bandwidth weight should remain uninitialized");
        NS_TEST_ASSERT_MSG_EQ(ToInt(disabledFixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Disabled per-VOQ bandwidth weight should not trigger below High");

        disabledFixture.PreloadSram(1024, 7);
        disabledFixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(disabledFixture.GetStep(),
                              0u,
                              "Disabled per-VOQ bandwidth weight should remain uninitialized");
        NS_TEST_ASSERT_MSG_EQ(
            ToInt(disabledFixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Disabled per-VOQ bandwidth weight should use the default DT threshold");
    }
};

class BandwidthAwareWeightCalculationRoundsDownTestCase : public TestCase
{
  public:
    BandwidthAwareWeightCalculationRoundsDownTestCase()
        : TestCase("Bandwidth-aware weight calculation rounds the score down")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(TrafficManagerConfig::DramTriggerMode::PROACTIVE,
                                             TrafficManagerConfig::WcachePolicy::FIFO,
                                             true);
        fixture.SetWeightUpdateTh(10);
        fixture.PreloadSram(2, 1);
        fixture.PreloadSram(6, 1);
        fixture.Dequeue(2);

        // score = (10 * 16) / (8 - 2) = 26.666..., so step must be 26, not 27.
        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetStep(),
                              26u,
                              "Bandwidth-aware weight score must be rounded down");
    }
};

class BbmVariantsEnablePerVoqBandwidthWeightTestCase : public TestCase
{
  public:
    BbmVariantsEnablePerVoqBandwidthWeightTestCase()
        : TestCase("BBM variants enable per-VOQ bandwidth weight calculation")
    {
    }

  private:
    void DoRun() override
    {
        constexpr const char* variants[] = {
            "bbm",
            "bbm-reactive",
            "bbm-pushout",
            "bbm-bandwidth-agnostic",
            "bbm-no-bandwidth",
        };

        for (const auto* variant : variants)
        {
            TrafficManagerConfig config;
            NS_TEST_ASSERT_MSG_EQ(config.ConfigureBbmVariant(variant),
                                  true,
                                  "Expected BBM variant is missing");
            NS_TEST_ASSERT_MSG_EQ(config.enablePerVoqBandwidthWeight,
                                  true,
                                  "Every BBM variant must enable per-VOQ bandwidth weights");
        }

        TrafficManagerConfig bandwidthAgnostic;
        bandwidthAgnostic.ConfigureBbmVariant("bbm-bandwidth-agnostic");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(bandwidthAgnostic.wcachePolicy),
            static_cast<int>(TrafficManagerConfig::WcachePolicy::FIFO),
            "Bandwidth-agnostic BBM must retain FIFO WCache while calculating VOQ weights");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(bandwidthAgnostic.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::PROACTIVE),
                              "Bandwidth-agnostic BBM must retain proactive triggering");
    }
};

class BandwidthAwareEvictionClearsCongestionBelowLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareEvictionClearsCongestionBelowLowThresholdTestCase()
        : TestCase("Bandwidth-aware eviction clears congestion once the queue falls below evict "
                   "low threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetEvictLowTh(1);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Bandwidth-aware eviction should clear congestion when total bytes "
                              "fall below evict low threshold");
    }
};

class BandwidthAwareEvictionClearsCongestionAtEqualLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareEvictionClearsCongestionAtEqualLowThresholdTestCase()
        : TestCase("Bandwidth-aware eviction clears congestion when total bytes equal evict low "
                   "threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetEvictLowTh(256);
        fixture.PreloadSram(256, 1);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Bandwidth-aware eviction should clear congestion when total bytes "
                              "equal the evict low threshold");
    }
};

class BandwidthAwareAdmissionStableUsesSramAboveLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionStableUsesSramAboveLowThresholdTestCase()
        : TestCase("Bandwidth-aware admission keeps stable queues in SRAM even above evict low "
                   "threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetEvictLowTh(256);
        fixture.PreloadSram(2 * 256, 2);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
            "Stable queues should enqueue into SRAM regardless of evict low threshold");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(result.dropClass),
            static_cast<int>(AdmissionControl::DropClass::NONE),
            "Successful bandwidth-aware SRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              1u,
                              "A 256-byte packet should reserve one SRAM slot");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Stable queues should not allocate write-cache chunks");
    }
};

class BandwidthAwareAdmissionStableUsesDtDropThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionStableUsesDtDropThresholdTestCase()
        : TestCase("Bandwidth-aware stable admission applies the SRAM DT drop threshold")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.PreloadSram(18 * 256, 18);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "Stable BBM admission should reject SRAM enqueue when its DT drop threshold fails");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "Stable BBM threshold failures should count as SRAM drops");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              0u,
                              "Failed stable BBM admission should not reserve SRAM slots");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Failed stable BBM admission should not spill to DRAM");
    }
};

class BandwidthAwareAdmissionCongestedUsesDramTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionCongestedUsesDramTestCase()
        : TestCase(
              "Bandwidth-aware admission sends congested queues through the existing DRAM path")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetState(VirtualOutputQueue::State::CONGEST);

        Ptr<QueueDiscItem> item = fixture.CreateItem(2048);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
            "Congested queues should enqueue into DRAM under bandwidth-aware admission");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(result.dropClass),
            static_cast<int>(AdmissionControl::DropClass::NONE),
            "Successful bandwidth-aware DRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              2u,
                              "A 2048-byte packet should reserve two write-cache chunks");
    }
};

class BandwidthAwareAdmissionStableDropsWhenSramIsFullTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionStableDropsWhenSramIsFullTestCase()
        : TestCase("Bandwidth-aware admission drops stable queues when SRAM is full instead of "
                   "spilling to DRAM")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.PreloadSram(20 * 256, 20);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "Stable queues should drop when SRAM is full instead of spilling to DRAM");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(result.dropClass),
            static_cast<int>(AdmissionControl::DropClass::SRAM),
            "Stable bandwidth-aware SRAM admission failures should count as SRAM drops");
        NS_TEST_ASSERT_MSG_EQ(
            item->GetPacket()->GetWcacheChunckOccupy(),
            0u,
            "Stable queues should not allocate write-cache chunks when SRAM admission fails");
    }
};

class BandwidthAwareAdmissionReusesOpenBundleWithoutFreeBundleTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionReusesOpenBundleWithoutFreeBundleTestCase()
        : TestCase("Bandwidth-aware admission reuses an open bundle and preserves its rank when no "
                   "free bundle remains")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture(
            TrafficManagerConfig::DramTriggerMode::PROACTIVE,
            TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetOpenDramBundle(1, 37);
        fixture.ExhaustFreeDramBundles();

        Ptr<QueueDiscItem> item = fixture.CreateItem(1024);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
            "BBM admission should reuse a fitting open bundle without requiring a free bundle");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(result.dropClass),
            static_cast<int>(AdmissionControl::DropClass::NONE),
            "Successful BBM open-bundle reuse should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              1u,
                              "BBM open-bundle reuse should reserve the required WCache chunk");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetRank(),
                              37u,
                              "BBM open-bundle reuse should preserve the bundle rank");
    }
};

class BandwidthAwareAdmissionNeedsFreeBundleForNewBundleTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionNeedsFreeBundleForNewBundleTestCase()
        : TestCase("Bandwidth-aware admission rejects a new bundle when no free bundle remains")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetOpenDramBundle(8);
        fixture.ExhaustFreeDramBundles();

        Ptr<QueueDiscItem> item = fixture.CreateItem(1024);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "BBM admission should reject a packet that needs a new bundle when none is free");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::DRAM),
                              "BBM new-bundle exhaustion should count as a DRAM drop");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Rejected BBM new-bundle admission should not reserve WCache chunks");
    }
};

class BandwidthAwareAdmissionProtectedQueueStaysInSramTestCase : public TestCase
{
  public:
    BandwidthAwareAdmissionProtectedQueueStaysInSramTestCase()
        : TestCase("Bandwidth-aware admission keeps protected SRAM-only queues on the SRAM path")
    {
    }

  private:
    void DoRun() override
    {
        BandwidthAwareControlFixture fixture;
        fixture.SetSramOnly(true);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
            "Protected queues should not be redirected to DRAM by bandwidth-aware admission");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(result.dropClass),
            static_cast<int>(AdmissionControl::DropClass::NONE),
            "Successful protected bandwidth-aware SRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Protected queues should not allocate write-cache chunks");
    }
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * \brief Bandwidth-Aware Control Test Suite
 */
static class BandwidthAwareControlTestSuite : public TestSuite
{
  public:
    BandwidthAwareControlTestSuite()
        : TestSuite("bandwidth-aware-control", UNIT)
    {
        AddTestCase(new BandwidthAwareEvictionUsesDtEvictThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new BandwidthAwareReactiveTriggerRequiresQueueAboveLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareEvictionKeepsStableAtEqualThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareProactiveUninitializedStepUsesDefaultDtThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareProactiveTriggerRequiresQueueAboveLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareProactiveTriggerUsesEvictionClassesTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwarePerVoqBandwidthWeightIsIndependentOfWcachePolicyTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareWeightCalculationRoundsDownTestCase(), TestCase::QUICK);
        AddTestCase(new BbmVariantsEnablePerVoqBandwidthWeightTestCase(), TestCase::QUICK);
        AddTestCase(new BandwidthAwareEvictionClearsCongestionBelowLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareEvictionClearsCongestionAtEqualLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionStableUsesSramAboveLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionStableUsesDtDropThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionCongestedUsesDramTestCase(), TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionStableDropsWhenSramIsFullTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionReusesOpenBundleWithoutFreeBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionNeedsFreeBundleForNewBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionProtectedQueueStaysInSramTestCase(),
                    TestCase::QUICK);
    }
} g_bandwidthAwareControlTestSuite; ///< the test suite
