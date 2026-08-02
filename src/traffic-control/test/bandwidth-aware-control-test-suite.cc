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
    explicit BandwidthAwareControlFixture(TrafficManagerConfig::DramTriggerMode trigger =
                                              TrafficManagerConfig::DramTriggerMode::PROACTIVE)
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
        fixture.SetPriorityDTEvictAlpha(1.0);
        fixture.PreloadSram(11 * 256, 11);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(
            ToInt(fixture.GetState()),
            ToInt(VirtualOutputQueue::State::CONGEST),
            "Bandwidth-aware eviction should use DT evict alpha to enter congestion");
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
        fixture.SetPriorityDTEvictAlpha(1.0);
        fixture.PreloadSram(10 * 256, 10);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(ToInt(fixture.GetState()),
                              ToInt(VirtualOutputQueue::State::STABLE),
                              "Bandwidth-aware eviction should require SRAM occupancy to be "
                              "strictly greater than the DT evict threshold");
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

class BandwidthAwareEvictionKeepsCongestionAtEqualLowThresholdTestCase : public TestCase
{
  public:
    BandwidthAwareEvictionKeepsCongestionAtEqualLowThresholdTestCase()
        : TestCase("Bandwidth-aware eviction keeps congestion when total bytes equal evict low "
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
                              ToInt(VirtualOutputQueue::State::CONGEST),
                              "Bandwidth-aware eviction should require total bytes to be strictly "
                              "below evict low threshold before leaving congestion");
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
        AddTestCase(new BandwidthAwareEvictionKeepsStableAtEqualThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareEvictionClearsCongestionBelowLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareEvictionKeepsCongestionAtEqualLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionStableUsesSramAboveLowThresholdTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionCongestedUsesDramTestCase(), TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionStableDropsWhenSramIsFullTestCase(),
                    TestCase::QUICK);
        AddTestCase(new BandwidthAwareAdmissionProtectedQueueStaysInSramTestCase(),
                    TestCase::QUICK);
    }
} g_bandwidthAwareControlTestSuite; ///< the test suite
