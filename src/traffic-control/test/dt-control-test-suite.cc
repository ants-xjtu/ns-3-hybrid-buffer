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

#include "ns3/DT-admission-control.h"
#include "ns3/DT-eviction-control.h"
#include "ns3/dram-bundle.h"
#include "ns3/hybrid-virtual-output-queue.h"
#include "ns3/mac48-address.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/on-chip-buffer.h"
#include "ns3/output-queue-manager.h"
#include "ns3/packet.h"
#include "ns3/queue-item.h"
#include "ns3/simulator.h"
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

class DtControlTestItem : public QueueDiscItem
{
  public:
    explicit DtControlTestItem(Ptr<Packet> packet)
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

class DtControlFixture
{
  public:
    DtControlFixture(
        TrafficManagerConfig::BufferModel bufferModel,
        TrafficManagerConfig::AdmissionPolicy admissionPolicy,
        TrafficManagerConfig::DramTriggerMode triggerMode =
            TrafficManagerConfig::DramTriggerMode::REACTIVE,
        TrafficManagerConfig::WcachePolicy wcachePolicy = TrafficManagerConfig::WcachePolicy::FIFO,
        bool enablePerVoqBandwidthWeight = false)
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 1;
        config.bufferModel = bufferModel;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        config.admissionPolicy = admissionPolicy;
        config.dramTriggerMode = triggerMode;
        config.wcachePolicy = wcachePolicy;
        config.enablePerVoqBandwidthWeight = enablePerVoqBandwidthWeight;
        config.sramBufferSize = 256;
        config.sramBufferNum = 20;
        config.wcacheChunckSize = 1024;
        config.wcacheChunckNum = 32;
        config.dramBufferSize = 8192;
        config.dramBufferNum = 8;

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
        m_tm->SetOffChipBuffer(m_offChipBuffer);

        m_voqManager = CreateObject<VirtualOutputQueueManager>();
        m_voqManager->SetNVOQ(config.nPort * config.nTrafficClass);
        for (uint32_t i = 0; i < m_voqManager->GetNVOQ(); ++i)
        {
            Ptr<VirtualOutputQueue> voq;
            if (bufferModel == TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM)
            {
                voq = CreateObject<HybridVirtualOutputQueue>();
            }
            else
            {
                voq = CreateObject<UnifiedVirtualOutputQueue>();
            }
            voq->SetId(i);
            m_voqManager->AddInternalQueue(voq);
        }
        m_voqManager->Initialize();
        m_tm->SetVOQManager(m_voqManager);

        m_admission = CreateObject<DTAdmissionControl>();
        m_tm->SetAdmissionControl(m_admission);

        m_eviction = CreateObject<DTEvictionControl>();
        m_tm->SetEvictionControl(m_eviction);
        m_eviction->SetEvictCallback(MakeCallback(&DtControlFixture::IgnoreEvict, this));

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
        return Create<DtControlTestItem>(packet);
    }

    void PreloadSram(uint32_t size, uint32_t sramBufferOccupy, uint32_t port = 0, uint32_t tc = 0)
    {
        Ptr<QueueDiscItem> item = CreateItem(size, port, tc);
        item->GetPacket()->SetSramBufferOccupy(sramBufferOccupy);
        m_onChipBuffer->Write(item);
        m_voqManager->Enqueue(item, m_tm->MapVOQId(port, tc));
    }

    void Dequeue(uint32_t credit, uint32_t port = 0, uint32_t tc = 0)
    {
        std::vector<Ptr<QueueDiscItem>> items;
        uint32_t remainingCredit = credit;
        const uint32_t id = m_tm->MapVOQId(port, tc);
        bool success = m_voqManager->GetInternalQueue(id)->Dequeue(remainingCredit, items);
        NS_ASSERT_MSG(success && !items.empty(),
                      "DtControlFixture::Dequeue: expected a dequeued item");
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

    void SetWcacheChunckNum(uint32_t num)
    {
        m_offChipBuffer->SetNTotalWcacheChunck(num);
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

    Ptr<DTAdmissionControl> GetAdmission() const
    {
        return m_admission;
    }

    Ptr<DTEvictionControl> GetEviction() const
    {
        return m_eviction;
    }

    uint32_t GetEvictCount() const
    {
        return m_evictCount;
    }

    void SetStep(uint32_t step, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetStep(m_tm->MapVOQId(port, tc), step);
    }

    uint64_t GetStep(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetStep(m_tm->MapVOQId(port, tc));
    }

    Ptr<TrafficManager> GetTrafficManager() const
    {
        return m_tm;
    }

  private:
    void IgnoreEvict()
    {
        ++m_evictCount;
    }

    Ptr<TrafficManager> m_tm;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<OffChipBuffer> m_offChipBuffer;
    Ptr<VirtualOutputQueueManager> m_voqManager;
    Ptr<DTAdmissionControl> m_admission;
    Ptr<DTEvictionControl> m_eviction;
    uint32_t m_evictCount{0};
};

class DtReactiveTriggerUsesEvictAlphaForSramEvictDramTestCase : public TestCase
{
  public:
    DtReactiveTriggerUsesEvictAlphaForSramEvictDramTestCase()
        : TestCase("DT reactive trigger uses evict alpha for SRAM_EVICT_DRAM")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM,
                                 TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(14 * 256, 14);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::CONGEST),
                              "SRAM_EVICT_DRAM should use dt evict alpha to enter congestion");
    }
};

class DtReactiveTriggerUsesEvictAlphaForDramDirectTestCase : public TestCase
{
  public:
    DtReactiveTriggerUsesEvictAlphaForDramDirectTestCase()
        : TestCase("DT reactive trigger uses evict alpha for DRAM_DIRECT")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(14 * 256, 14);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::CONGEST),
                              "Reactive congestion detection must not depend on BufferModel");

        NS_TEST_ASSERT_MSG_EQ(fixture.GetEvictCount(),
                              0u,
                              "DT spill must not push existing SRAM packets into DRAM");
    }
};

class DtReactiveTriggerRequiresQueueAboveLowThresholdTestCase : public TestCase
{
  public:
    DtReactiveTriggerRequiresQueueAboveLowThresholdTestCase()
        : TestCase("DT reactive trigger requires queue bytes above the low threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        constexpr uint32_t lowThreshold = 14 * 256;
        fixture.SetEvictLowTh(lowThreshold);
        fixture.PreloadSram(lowThreshold, 14);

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

class DtProactiveUninitializedStepUsesDefaultDtThresholdTestCase : public TestCase
{
  public:
    DtProactiveUninitializedStepUsesDefaultDtThresholdTestCase()
        : TestCase("DT proactive uninitialized step uses the default DT threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM,
                                 TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                                 TrafficManagerConfig::DramTriggerMode::PROACTIVE);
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

class DtProactiveTriggerRequiresQueueAboveLowThresholdTestCase : public TestCase
{
  public:
    DtProactiveTriggerRequiresQueueAboveLowThresholdTestCase()
        : TestCase("DT proactive trigger requires queue bytes above the low threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID,
                                 TrafficManagerConfig::DramTriggerMode::PROACTIVE);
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

class DtProactiveTriggerUsesEvictionClassesTestCase : public TestCase
{
  public:
    DtProactiveTriggerUsesEvictionClassesTestCase()
        : TestCase("DT proactive trigger uses step-based eviction classes")
    {
    }

  private:
    void DoRun() override
    {
        struct EvictionClass
        {
            uint32_t encodedWeight;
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
            DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                     TrafficManagerConfig::AdmissionPolicy::HYBRID,
                                     TrafficManagerConfig::DramTriggerMode::PROACTIVE);
            fixture.SetEvictLowTh(1);
            fixture.SetStep(test.encodedWeight);

            fixture.PreloadSram(1024, test.stableOccupancy);
            fixture.GetEviction()->CheckEviction();
            NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                                  ToInt(VirtualOutputQueue::State::STABLE),
                                  "DT proactive must remain stable at the class DT threshold");

            fixture.PreloadSram(1, 1);
            fixture.GetEviction()->CheckEviction();
            NS_TEST_ASSERT_MSG_EQ(
                ToInt(fixture.GetState()),
                ToInt(VirtualOutputQueue::State::CONGEST),
                "DT proactive must enter congestion above the class DT threshold");
        }
    }
};

class DtEvictionClearsCongestionAtLowThresholdTestCase : public TestCase
{
  public:
    DtEvictionClearsCongestionAtLowThresholdTestCase()
        : TestCase("DT eviction clears congestion once the queue falls below the low threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetEvictLowTh(1);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::STABLE),
            "DT eviction should clear congestion when the queue is below the low threshold");
    }
};

class DtAdmissionSramOnlyUsesDropThresholdTestCase : public TestCase
{
  public:
    DtAdmissionSramOnlyUsesDropThresholdTestCase()
        : TestCase("DT admission under SRAM_ONLY uses the drop threshold and otherwise drops")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM,
                                 TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        fixture.PreloadSram(19 * 256, 19);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "SRAM_ONLY DT admission should drop when the drop-alpha threshold fails");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "SRAM_ONLY DT threshold failures should count as SRAM drops");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "SRAM_ONLY DT admission should not spill packets to DRAM");
    }
};

class DtAdmissionHybridStableUsesSramTestCase : public TestCase
{
  public:
    DtAdmissionHybridStableUsesSramTestCase()
        : TestCase("DT HYBRID admission keeps stable queues in SRAM")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
            "Stable queues should enqueue new packets into SRAM under DT HYBRID admission");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful DT SRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              1u,
                              "A 256-byte packet should reserve one SRAM slot");
    }
};

class DtAdmissionHybridStableUsesDtDropThresholdTestCase : public TestCase
{
  public:
    DtAdmissionHybridStableUsesDtDropThresholdTestCase()
        : TestCase("DT HYBRID stable admission applies the SRAM DT drop threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.PreloadSram(18 * 256, 18);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "Stable DT admission should reject SRAM enqueue when its DT drop threshold fails");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "Stable DT threshold failures should count as SRAM drops");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              0u,
                              "Failed stable DT admission should not reserve SRAM slots");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Failed stable DT admission should not spill to DRAM");
    }
};

class DtAdmissionHybridCongestUsesDramTestCase : public TestCase
{
  public:
    DtAdmissionHybridCongestUsesDramTestCase()
        : TestCase("DT HYBRID admission sends congested queues to DRAM")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);

        Ptr<QueueDiscItem> item = fixture.CreateItem(2048);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
            "Congested queues should enqueue into DRAM under DT HYBRID admission");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful DT DRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              2u,
                              "A 2048-byte packet should reserve two write-cache chunks");
    }
};

class DtAdmissionHybridStableDoesNotSpillTestCase : public TestCase
{
  public:
    DtAdmissionHybridStableDoesNotSpillTestCase()
        : TestCase("DT HYBRID admission drops stable queues when SRAM is unavailable")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.PreloadSram(20 * 256, 20);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "Stable queues should drop when SRAM is full instead of spilling to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "Stable DT SRAM admission failures should count as SRAM drops");
    }
};

class DtAdmissionHybridWcacheFailureFallsBackToSramTestCase : public TestCase
{
  public:
    DtAdmissionHybridWcacheFailureFallsBackToSramTestCase()
        : TestCase("DT HYBRID admission falls back to SRAM when WCache admission fails")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetWcacheChunckNum(0);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
            "Congested DT admission should fall back to SRAM when WCache is unavailable");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful DT SRAM fallback should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              1u,
                              "DT SRAM fallback should reserve the required SRAM slot");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "DT SRAM fallback should not reserve WCache chunks");
    }
};

class DtAdmissionHybridWcacheAndDtThresholdFailureDropsTestCase : public TestCase
{
  public:
    DtAdmissionHybridWcacheAndDtThresholdFailureDropsTestCase()
        : TestCase("DT HYBRID admission drops when WCache and SRAM DT admission fail")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.PreloadSram(16 * 256, 16);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetWcacheChunckNum(0);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "Congested DT admission should drop when WCache and the SRAM DT threshold fail");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "Failed DT SRAM fallback should count as an SRAM drop");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              0u,
                              "Failed DT SRAM fallback should not reserve SRAM slots");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Failed DT SRAM fallback should not reserve WCache chunks");
    }
};

class DtAdmissionHybridReusesOpenBundleWithoutFreeBundleTestCase : public TestCase
{
  public:
    DtAdmissionHybridReusesOpenBundleWithoutFreeBundleTestCase()
        : TestCase("DT HYBRID admission reuses an open bundle when no free bundle remains")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetOpenDramBundle(1);
        fixture.ExhaustFreeDramBundles();

        Ptr<QueueDiscItem> item = fixture.CreateItem(1024);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
            "DT admission should reuse a fitting open bundle without requiring a free bundle");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful open-bundle reuse should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              1u,
                              "Open-bundle reuse should reserve the required WCache chunk");
    }
};

class DtAdmissionHybridNeedsFreeBundleForNewBundleTestCase : public TestCase
{
  public:
    DtAdmissionHybridNeedsFreeBundleForNewBundleTestCase()
        : TestCase("DT HYBRID admission rejects a new bundle when no free bundle remains")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);
        fixture.SetOpenDramBundle(8);
        fixture.ExhaustFreeDramBundles();

        Ptr<QueueDiscItem> item = fixture.CreateItem(1024);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::DROP,
            "DT admission should reject a packet that needs a new bundle when none is free");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::DRAM),
                              "New-bundle exhaustion should count as a DRAM drop");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "Rejected new-bundle admission should not reserve WCache chunks");
    }
};

class DtAdmissionProtectedQueueStaysInSramTestCase : public TestCase
{
  public:
    DtAdmissionProtectedQueueStaysInSramTestCase()
        : TestCase(
              "DT protected SRAM-only queues keep using the SRAM threshold under HYBRID admission")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.SetSramOnly(true);
        fixture.SetState(VirtualOutputQueue::State::CONGEST);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(
            result.result,
            AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
            "Protected queues should not be redirected to DRAM by DT HYBRID admission");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful protected DT SRAM admission should not set a drop class");
    }
};

class DtTrafficManagerArrivalStatsTestCase : public TestCase
{
  public:
    DtTrafficManagerArrivalStatsTestCase()
        : TestCase("TrafficManager counts accepted and rejected ingress packets once")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        // CheckAdmission's successful path requests credits, so provide an output manager
        // whose zero-sized egress buffer prevents a scheduler callback in this unit test.
        Ptr<OutputQueueManager> oqManager = CreateObject<OutputQueueManager>();
        oqManager->SetPortId(0);
        oqManager->SetEgressBufferSize(0);
        tm->AddOQManager(oqManager);

        tm->CheckAdmission(fixture.CreateItem(256));

        const TrafficManager::Stats& afterAccept = tm->GetStats();
        NS_TEST_ASSERT_MSG_EQ(afterAccept.nTotalArrivedPackets,
                              1u,
                              "An accepted ingress packet should increment arrival packets");
        NS_TEST_ASSERT_MSG_EQ(afterAccept.nTotalArrivedBytes,
                              256u,
                              "An accepted ingress packet should increment arrival bytes");
        NS_TEST_ASSERT_MSG_EQ(afterAccept.nTotalDroppedPackets,
                              0u,
                              "The accepted ingress packet should not be counted as dropped");

        tm->GetVOQManager()->SetMaxQueueSize(tm->MapVOQId(0, 0), 256);
        tm->CheckAdmission(fixture.CreateItem(128));

        const TrafficManager::Stats& afterReject = tm->GetStats();
        NS_TEST_ASSERT_MSG_EQ(afterReject.nTotalArrivedPackets,
                              2u,
                              "A rejected ingress packet should be counted once at arrival");
        NS_TEST_ASSERT_MSG_EQ(afterReject.nTotalArrivedBytes,
                              384u,
                              "Arrival bytes should include accepted and rejected packets once");
        NS_TEST_ASSERT_MSG_EQ(afterReject.nTotalDroppedPackets,
                              1u,
                              "The second packet should be rejected by the VOQ limit");
        NS_TEST_ASSERT_MSG_EQ(afterReject.nTotalDroppedBytes,
                              128u,
                              "The rejected packet should contribute its dropped bytes");
        NS_TEST_ASSERT_MSG_EQ(afterReject.nTotalBufferedPackets,
                              1u,
                              "Rejecting a packet should leave only the accepted packet buffered");

        Simulator::Destroy();
    }
};

class DtVariantConfigurationTestCase : public TestCase
{
  public:
    DtVariantConfigurationTestCase()
        : TestCase("DT variants map to independent trigger, buffer, and bandwidth modes")
    {
    }

  private:
    void DoRun() override
    {
        TrafficManagerConfig config;

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt"), true, "dt missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bmPolicy),
                              static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
                              "dt must use DT control");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                              static_cast<int>(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM),
                              "dt must push SRAM packets to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::REACTIVE),
                              "dt must use reactive congestion detection");
        NS_TEST_ASSERT_MSG_EQ(config.enablePerVoqBandwidthWeight,
                              false,
                              "dt must disable per-VOQ bandwidth weights by default");
        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-evict"),
                              true,
                              "legacy dt-evict alias missing");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-spill"), true, "dt-spill missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                              static_cast<int>(TrafficManagerConfig::BufferModel::DRAM_DIRECT),
                              "dt-spill must send new congested arrivals directly to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.admissionPolicy),
                              static_cast<int>(TrafficManagerConfig::AdmissionPolicy::HYBRID),
                              "dt-spill must allow direct DRAM admission");
        NS_TEST_ASSERT_MSG_EQ(config.enablePerVoqBandwidthWeight,
                              false,
                              "dt-spill must disable per-VOQ bandwidth weights by default");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-bandwidth-aware"),
                              true,
                              "dt-bandwidth-aware missing");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(config.bmPolicy),
            static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
            "dt-bandwidth-aware must use the DT eviction controller");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(config.wcachePolicy),
            static_cast<int>(TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE),
            "dt-bandwidth-aware must enable bandwidth-aware WCache scheduling");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::REACTIVE),
                              "dt-bandwidth-aware must retain reactive DT congestion detection");
        NS_TEST_ASSERT_MSG_EQ(config.enablePerVoqBandwidthWeight,
                              true,
                              "dt-bandwidth-aware must enable per-VOQ bandwidth weights");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-proactive"),
                              true,
                              "dt-proactive missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bmPolicy),
                              static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
                              "dt-proactive must retain ordinary DT scheduling");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::PROACTIVE),
                              "dt-proactive must use step-based DT thresholds");
        NS_TEST_ASSERT_MSG_EQ(config.enablePerVoqBandwidthWeight,
                              true,
                              "dt-proactive must enable per-VOQ bandwidth weights");
    }
};

class DtDisabledPerVoqBandwidthWeightDoesNotUpdateWeightTestCase : public TestCase
{
  public:
    DtDisabledPerVoqBandwidthWeightDoesNotUpdateWeightTestCase()
        : TestCase("DT disabled per-VOQ bandwidth weight preserves the encoded weight")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID,
                                 TrafficManagerConfig::DramTriggerMode::REACTIVE,
                                 TrafficManagerConfig::WcachePolicy::BANDWIDTH_AWARE,
                                 false);
        constexpr uint32_t initialStep = 7;
        fixture.SetStep(initialStep);
        fixture.GetEviction()->SetUpdateThreshold(1);
        fixture.PreloadSram(1, 1);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetStep(),
                              static_cast<uint64_t>(initialStep),
                              "Disabled per-VOQ bandwidth weight must preserve the encoded weight");
    }
};

class DtWeightCalculationRoundsDownTestCase : public TestCase
{
  public:
    DtWeightCalculationRoundsDownTestCase()
        : TestCase("DT weight calculation rounds the score down")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID,
                                 TrafficManagerConfig::DramTriggerMode::PROACTIVE,
                                 TrafficManagerConfig::WcachePolicy::FIFO,
                                 true);
        fixture.GetEviction()->SetUpdateThreshold(10);
        fixture.PreloadSram(2, 1);
        fixture.PreloadSram(6, 1);
        fixture.Dequeue(2);

        // score = (10 * 16) / (8 - 2) = 26.666..., so step must be 26, not 27.
        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetStep(), 26u, "DT weight score must be rounded down");
    }
};

class DtEnabledPerVoqBandwidthWeightUpdatesWeightWithFifoTestCase : public TestCase
{
  public:
    DtEnabledPerVoqBandwidthWeightUpdatesWeightWithFifoTestCase()
        : TestCase("DT enabled per-VOQ bandwidth weight updates with FIFO WCache")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::DRAM_DIRECT,
                                 TrafficManagerConfig::AdmissionPolicy::HYBRID,
                                 TrafficManagerConfig::DramTriggerMode::PROACTIVE,
                                 TrafficManagerConfig::WcachePolicy::FIFO,
                                 true);
        fixture.GetEviction()->SetUpdateThreshold(1);
        fixture.PreloadSram(1, 1);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetStep(),
                              16u,
                              "Enabled per-VOQ bandwidth weight must update under FIFO WCache");
    }
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * \brief DT Control Test Suite
 */
static class DtControlTestSuite : public TestSuite
{
  public:
    DtControlTestSuite()
        : TestSuite("dt-control", UNIT)
    {
        AddTestCase(new DtVariantConfigurationTestCase(), TestCase::QUICK);
        AddTestCase(new DtDisabledPerVoqBandwidthWeightDoesNotUpdateWeightTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtWeightCalculationRoundsDownTestCase(), TestCase::QUICK);
        AddTestCase(new DtEnabledPerVoqBandwidthWeightUpdatesWeightWithFifoTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtReactiveTriggerUsesEvictAlphaForSramEvictDramTestCase(), TestCase::QUICK);
        AddTestCase(new DtReactiveTriggerUsesEvictAlphaForDramDirectTestCase(), TestCase::QUICK);
        AddTestCase(new DtReactiveTriggerRequiresQueueAboveLowThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtProactiveUninitializedStepUsesDefaultDtThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtProactiveTriggerRequiresQueueAboveLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtProactiveTriggerUsesEvictionClassesTestCase(), TestCase::QUICK);
        AddTestCase(new DtEvictionClearsCongestionAtLowThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionSramOnlyUsesDropThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridStableUsesSramTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridStableUsesDtDropThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridCongestUsesDramTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridStableDoesNotSpillTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridWcacheFailureFallsBackToSramTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridWcacheAndDtThresholdFailureDropsTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridReusesOpenBundleWithoutFreeBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridNeedsFreeBundleForNewBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(new DtAdmissionProtectedQueueStaysInSramTestCase(), TestCase::QUICK);
    }
} g_dtControlTestSuite; ///< the test suite

static class TrafficManagerArrivalStatsTestSuite : public TestSuite
{
  public:
    TrafficManagerArrivalStatsTestSuite()
        : TestSuite("traffic-manager-arrival-stats", UNIT)
    {
        AddTestCase(new DtTrafficManagerArrivalStatsTestCase(), TestCase::QUICK);
    }
} g_trafficManagerArrivalStatsTestSuite; ///< the TrafficManager arrival stats test suite
