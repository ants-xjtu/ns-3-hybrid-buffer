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
#include "ns3/hybrid-virtual-output-queue.h"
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
    DtControlFixture(TrafficManagerConfig::BufferModel bufferModel,
                     TrafficManagerConfig::AdmissionPolicy admissionPolicy,
                     TrafficManagerConfig::DramTriggerMode triggerMode =
                         TrafficManagerConfig::DramTriggerMode::REACTIVE)
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 1;
        config.bufferModel = bufferModel;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        config.admissionPolicy = admissionPolicy;
        config.dramTriggerMode = triggerMode;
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

    void SetState(VirtualOutputQueue::State state, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetState(m_tm->MapVOQId(port, tc), state);
    }

    VirtualOutputQueue::State GetState(uint32_t port = 0, uint32_t tc = 0) const
    {
        return m_voqManager->GetState(m_tm->MapVOQId(port, tc));
    }

    void SetEvictLowTh(uint64_t lowTh, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetEvictLowTh(m_tm->MapVOQId(port, tc), lowTh);
    }

    void SetSramOnly(bool flag, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetSramOnlyFlag(m_tm->MapVOQId(port, tc), flag);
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

class DtProactiveTriggerUsesQueueThresholdTestCase : public TestCase
{
  public:
    DtProactiveTriggerUsesQueueThresholdTestCase()
        : TestCase("DT proactive trigger uses the fixed per-queue byte threshold")
    {
    }

  private:
    void DoRun() override
    {
        DtControlFixture fixture(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM,
                                 TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY,
                                 TrafficManagerConfig::DramTriggerMode::PROACTIVE);
        fixture.SetEvictLowTh(1);
        fixture.PreloadSram(14 * 256, 14);

        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Proactive mode must ignore the reactive occupancy threshold");

        fixture.PreloadSram((1 << 20) - (14 * 256), 1);
        fixture.GetEviction()->CheckEviction();
        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::CONGEST),
                              "Proactive mode should enter congestion at 1 MiB");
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

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-evict"), true, "dt-evict missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bmPolicy),
                              static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
                              "dt-evict must use DT control");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                              static_cast<int>(TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM),
                              "dt-evict must push SRAM packets to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::REACTIVE),
                              "dt-evict must use reactive congestion detection");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-spill"), true, "dt-spill missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                              static_cast<int>(TrafficManagerConfig::BufferModel::DRAM_DIRECT),
                              "dt-spill must send new congested arrivals directly to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.admissionPolicy),
                              static_cast<int>(TrafficManagerConfig::AdmissionPolicy::HYBRID),
                              "dt-spill must allow direct DRAM admission");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-bandwidth-aware"),
                              true,
                              "dt-bandwidth-aware missing");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(config.bmPolicy),
            static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT_BANDWIDTH_AWARE),
            "dt-bandwidth-aware must use the isolated DT bandwidth-aware controller");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::REACTIVE),
                              "dt-bandwidth-aware must retain reactive DT congestion detection");

        NS_TEST_ASSERT_MSG_EQ(config.ConfigureDtVariant("dt-proactive"),
                              true,
                              "dt-proactive missing");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bmPolicy),
                              static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
                              "dt-proactive must retain ordinary DT scheduling");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.dramTriggerMode),
                              static_cast<int>(TrafficManagerConfig::DramTriggerMode::PROACTIVE),
                              "dt-proactive must use the 1 MiB proactive trigger");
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
        AddTestCase(new DtReactiveTriggerUsesEvictAlphaForSramEvictDramTestCase(), TestCase::QUICK);
        AddTestCase(new DtReactiveTriggerUsesEvictAlphaForDramDirectTestCase(), TestCase::QUICK);
        AddTestCase(new DtProactiveTriggerUsesQueueThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtEvictionClearsCongestionAtLowThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionSramOnlyUsesDropThresholdTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridStableUsesSramTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridCongestUsesDramTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionHybridStableDoesNotSpillTestCase(), TestCase::QUICK);
        AddTestCase(new DtAdmissionProtectedQueueStaysInSramTestCase(), TestCase::QUICK);
    }
} g_dtControlTestSuite; ///< the test suite
