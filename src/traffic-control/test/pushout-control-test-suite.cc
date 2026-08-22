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

#include "ns3/credit-scheduler.h"
#include "ns3/hybrid-virtual-output-queue.h"
#include "ns3/mac48-address.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/on-chip-buffer.h"
#include "ns3/packet.h"
#include "ns3/pushout-admission-control.h"
#include "ns3/pushout-eviction-control.h"
#include "ns3/queue-item.h"
#include "ns3/test.h"
#include "ns3/traffic-manager.h"
#include "ns3/traffic-manager-config.h"
#include "ns3/uinteger.h"
#include "ns3/virtual-output-queue-manager.h"

#include <vector>

using namespace ns3;

namespace
{

class PushoutControlTestItem : public QueueDiscItem
{
  public:
    explicit PushoutControlTestItem(Ptr<Packet> packet)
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

class PushoutControlFixture
{
  public:
    PushoutControlFixture()
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 4;
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        config.sramBufferSize = 256;
        config.sramBufferNum = 128;
        config.wcacheChunckSize = 1024;
        config.wcacheChunckNum = 32;
        config.dramBufferSize = 8192;
        config.dramBufferNum = 8;

        m_tm = CreateObject<TrafficManager>();
        m_tm->SetConfig(config);
        m_tm->SetNPort(config.nPort);
        m_tm->SetNTrafficClass(config.nTrafficClass);
        for (uint32_t tc = 0; tc < config.nTrafficClass; ++tc)
        {
            m_tm->SetPriorityDTDropAlpha(tc, 0.25);
            m_tm->SetPriorityDTEvictAlpha(tc, 1.0);
        }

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
            Ptr<HybridVirtualOutputQueue> voq = CreateObject<HybridVirtualOutputQueue>();
            voq->SetId(i);
            m_voqManager->AddInternalQueue(voq);
        }
        m_voqManager->Initialize();
        m_tm->SetVOQManager(m_voqManager);

        Ptr<InternalNode> root = CreateObject<InternalNode>();
        root->SetPolicy(ScheduleNode::Policy::SP);
        for (uint32_t tc = 0; tc < config.nTrafficClass; ++tc)
        {
            Ptr<LeafNode> leaf = CreateObject<LeafNode>();
            leaf->SetPolicy(ScheduleNode::Policy::RR);
            for (uint32_t port = 0; port < config.nPort; ++port)
            {
                leaf->AddChild(GetVoq(port, tc));
            }
            root->AddChild(leaf);
        }
        m_tm->SetEvictScheduler(root);

        m_admission = CreateObject<PushoutAdmissionControl>();
        m_tm->SetAdmissionControl(m_admission);

        m_eviction = CreateObject<PushoutEvictionControl>();
        m_tm->SetEvictionControl(m_eviction);
        m_eviction->SetAttribute("LowFreeSramBuffers", UintegerValue(64));
        m_eviction->SetEvictCallback(MakeCallback(&PushoutControlFixture::RunEvictScheduler, this));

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
        return Create<PushoutControlTestItem>(packet);
    }

    std::vector<Ptr<QueueDiscItem>> PreloadSramItems(uint32_t count,
                                                     uint32_t size,
                                                     uint32_t port = 0,
                                                     uint32_t tc = 0)
    {
        std::vector<Ptr<QueueDiscItem>> items;
        items.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            Ptr<QueueDiscItem> item = CreateItem(size, port, tc);
            uint32_t sramBufferOccupy =
                (size + m_tm->GetOnChipBufferSize() - 1) / m_tm->GetOnChipBufferSize();
            item->GetPacket()->SetSramBufferOccupy(sramBufferOccupy);
            m_onChipBuffer->Write(item);
            m_voqManager->Enqueue(item, m_tm->MapVOQId(port, tc));
            items.emplace_back(item);
        }
        return items;
    }

    Ptr<HybridVirtualOutputQueue> GetVoq(uint32_t port, uint32_t tc) const
    {
        return DynamicCast<HybridVirtualOutputQueue>(
            m_voqManager->GetInternalQueue(m_tm->MapVOQId(port, tc)));
    }

    VirtualOutputQueue::State GetState(uint32_t port, uint32_t tc) const
    {
        return m_voqManager->GetState(m_tm->MapVOQId(port, tc));
    }

    void SetMaxQueueSize(uint32_t size, uint32_t port = 0, uint32_t tc = 0)
    {
        m_voqManager->SetMaxQueueSize(m_tm->MapVOQId(port, tc), size);
    }

    void SetSramOnly(bool flag, uint32_t port, uint32_t tc)
    {
        m_voqManager->SetSramOnlyFlag(m_tm->MapVOQId(port, tc), flag);
    }

    uint32_t CountCongestedVoqs() const
    {
        uint32_t total = 0;
        for (uint32_t id = 0; id < m_voqManager->GetNVOQ(); ++id)
        {
            if (m_voqManager->GetState(id) == VirtualOutputQueue::State::CONGEST)
            {
                ++total;
            }
        }
        NS_ASSERT_MSG(total == m_voqManager->GetNCongestedVOQ(),
                      "Incremental congested VOQ count should match the queue states");
        return m_voqManager->GetNCongestedVOQ();
    }

    Ptr<PushoutAdmissionControl> GetAdmission() const
    {
        return m_admission;
    }

    Ptr<PushoutEvictionControl> GetEviction() const
    {
        return m_eviction;
    }

    const std::vector<Ptr<QueueDiscItem>>& GetLastEvictedItems() const
    {
        return m_lastEvictedItems;
    }

    uint32_t GetEvictCallbackCount() const
    {
        return m_evictCallbackCount;
    }

  private:
    void RunEvictScheduler()
    {
        ++m_evictCallbackCount;
        m_lastEvictedItems.clear();

        uint32_t maxChunckNum = m_tm->GetOffChipBufferSize() / m_tm->GetWcacheChunckSize();
        Ptr<ScheduleNode> scheduler = m_tm->GetEvictScheduler();
        NS_ASSERT_MSG(scheduler, "PushoutControlFixture::RunEvictScheduler: missing evict scheduler");
        bool ok = scheduler->Schedule(m_tm->GetWcacheChunckSize(), maxChunckNum, m_lastEvictedItems);
        NS_ASSERT_MSG(ok, "PushoutControlFixture::RunEvictScheduler: evict scheduler found no victim");
    }

    Ptr<TrafficManager> m_tm;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<OffChipBuffer> m_offChipBuffer;
    Ptr<VirtualOutputQueueManager> m_voqManager;
    Ptr<PushoutAdmissionControl> m_admission;
    Ptr<PushoutEvictionControl> m_eviction;
    std::vector<Ptr<QueueDiscItem>> m_lastEvictedItems;
    uint32_t m_evictCallbackCount = 0;
};

class PushoutAdmissionUsesFreeSramTestCase : public TestCase
{
  public:
    PushoutAdmissionUsesFreeSramTestCase()
        : TestCase("Pushout admission uses free SRAM instead of the DT alpha threshold")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(16, 1024, 0, 0);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256, 0, 0);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
                              "Pushout should admit whenever the packet still fits in free SRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful pushout admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              1u,
                              "A 256-byte packet should reserve exactly one SRAM buffer");
    }
};

class PushoutAdmissionDropsOnSramExhaustionTestCase : public TestCase
{
  public:
    PushoutAdmissionDropsOnSramExhaustionTestCase()
        : TestCase("Pushout admission drops when SRAM does not have enough free buffers")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(128, 256, 0, 0);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256, 0, 0);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::DROP,
                              "Pushout should drop when the packet does not fit in free SRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "SRAM exhaustion should count as an SRAM drop");
    }
};

class PushoutAdmissionPreservesAqmDropTestCase : public TestCase
{
  public:
    PushoutAdmissionPreservesAqmDropTestCase()
        : TestCase("Pushout admission preserves the max-queue-size AQM drop behavior")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.SetMaxQueueSize(100, 0, 0);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256, 0, 0);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::DROP,
                              "Pushout should still drop packets that exceed the VOQ max queue size");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::AQM),
                              "VOQ max queue size failures should count as AQM drops");
    }
};

class PushoutEvictionStaysIdleAboveWatermarkTestCase : public TestCase
{
  public:
    PushoutEvictionStaysIdleAboveWatermarkTestCase()
        : TestCase("Pushout eviction stays idle while free SRAM remains above the low watermark")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(15, 1024, 0, 3); // 60 buffers, free SRAM = 68

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetEvictCallbackCount(),
                              0u,
                              "Pushout should not trigger eviction while free SRAM stays above the watermark");
        NS_TEST_ASSERT_MSG_EQ(fixture.CountCongestedVoqs(),
                              0u,
                              "No VOQ should be marked congested when pushout does not trigger");
    }
};

class PushoutEvictionPrefersLowerPriorityTestCase : public TestCase
{
  public:
    PushoutEvictionPrefersLowerPriorityTestCase()
        : TestCase("Pushout eviction prefers lower-priority queues before larger higher-priority queues")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(12, 1024, 0, 0); // 48 buffers
        fixture.PreloadSramItems(8, 1024, 0, 3);  // 32 buffers, lower priority

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(fixture.GetEvictCallbackCount(),
                              1u,
                              "Pushout should trigger once free SRAM reaches the watermark");
        NS_TEST_ASSERT_MSG_EQ(fixture.CountCongestedVoqs(),
                              1u,
                              "Pushout should mark exactly one victim VOQ");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(0, 0)),
                              static_cast<int>(VirtualOutputQueue::State::STABLE),
                              "Higher-priority queues should stay stable");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(0, 3)),
                              static_cast<int>(VirtualOutputQueue::State::CONGEST),
                              "The lowest-priority eligible queue should become the victim");

        const auto& items = fixture.GetLastEvictedItems();
        NS_TEST_ASSERT_MSG_GT(items.size(),
                              0u,
                              "Pushout should evict a non-empty batch from the chosen victim queue");
        for (const auto& item : items)
        {
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmDstPort(),
                                  0u,
                                  "Pushout should only evict from the chosen victim queue");
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmTrafficClass(),
                                  3u,
                                  "Pushout should evict from the lower-priority victim queue");
        }
    }
};

class PushoutEvictionPrefersLargestQueueWithinPriorityTestCase : public TestCase
{
  public:
    PushoutEvictionPrefersLargestQueueWithinPriorityTestCase()
        : TestCase("Pushout eviction prefers the largest SRAM queue within one priority level")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(6, 1024, 0, 1); // 24 buffers
        fixture.PreloadSramItems(8, 1024, 0, 3); // 32 buffers
        fixture.PreloadSramItems(4, 1024, 1, 3); // 16 buffers

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(0, 3)),
                              static_cast<int>(VirtualOutputQueue::State::CONGEST),
                              "The largest queue within the lowest priority should be selected");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(1, 3)),
                              static_cast<int>(VirtualOutputQueue::State::STABLE),
                              "Smaller queues in the same priority should not be selected");

        for (const auto& item : fixture.GetLastEvictedItems())
        {
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmDstPort(),
                                  0u,
                                  "Pushout should evict only from the largest queue in the chosen priority");
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmTrafficClass(),
                                  3u,
                                  "Pushout should keep the chosen priority level consistent across the batch");
        }
    }
};

class PushoutEvictionBreaksTiesByVoqIdTestCase : public TestCase
{
  public:
    PushoutEvictionBreaksTiesByVoqIdTestCase()
        : TestCase("Pushout eviction breaks victim ties by smaller VOQ id")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(8, 1024, 0, 3);
        fixture.PreloadSramItems(8, 1024, 1, 3);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(0, 3)),
                              static_cast<int>(VirtualOutputQueue::State::CONGEST),
                              "The smaller VOQ id should win exact ties");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(1, 3)),
                              static_cast<int>(VirtualOutputQueue::State::STABLE),
                              "Only the lower-id VOQ should be selected on ties");

        for (const auto& item : fixture.GetLastEvictedItems())
        {
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmDstPort(),
                                  0u,
                                  "The lower-id VOQ should supply the eviction batch");
        }
    }
};

class PushoutEvictionSkipsProtectedQueuesTestCase : public TestCase
{
  public:
    PushoutEvictionSkipsProtectedQueuesTestCase()
        : TestCase("Pushout eviction skips protected SRAM-only queues")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        fixture.PreloadSramItems(10, 1024, 0, 2);
        fixture.PreloadSramItems(10, 1024, 1, 3);
        fixture.SetSramOnly(true, 1, 3);

        fixture.GetEviction()->CheckEviction();

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(1, 3)),
                              static_cast<int>(VirtualOutputQueue::State::STABLE),
                              "Protected queues should never become pushout victims");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(fixture.GetState(0, 2)),
                              static_cast<int>(VirtualOutputQueue::State::CONGEST),
                              "Pushout should fall back to the next eligible queue");

        for (const auto& item : fixture.GetLastEvictedItems())
        {
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmDstPort(),
                                  0u,
                                  "Protected queues should not contribute to the eviction batch");
            NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetTmTrafficClass(),
                                  2u,
                                  "Pushout should pick the next-lowest unprotected priority");
        }
    }
};

class PushoutEvictionReusesHybridBatchPathTestCase : public TestCase
{
  public:
    PushoutEvictionReusesHybridBatchPathTestCase()
        : TestCase("Pushout eviction reuses the existing HybridVirtualOutputQueue head batch path")
    {
    }

  private:
    void DoRun() override
    {
        PushoutControlFixture fixture;
        std::vector<Ptr<QueueDiscItem>> victimItems = fixture.PreloadSramItems(10, 1024, 0, 3);
        fixture.PreloadSramItems(12, 1024, 1, 0);

        fixture.GetEviction()->CheckEviction();

        const auto& items = fixture.GetLastEvictedItems();
        NS_TEST_ASSERT_MSG_EQ(items.size(),
                              8u,
                              "Pushout should batch queue-head packets up to the existing HBM bundle limit");

        for (std::size_t i = 0; i < items.size(); ++i)
        {
            NS_TEST_ASSERT_MSG_EQ(items[i]->GetPacket()->GetUid(),
                                  victimItems[i]->GetPacket()->GetUid(),
                                  "Pushout should evict the victim queue in FIFO queue-head order");
        }

        Ptr<HybridVirtualOutputQueue> voq = fixture.GetVoq(0, 3);
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramTotalPackets(),
                              2u,
                              "Only the unevicted tail packets should remain in SRAM after one batch");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramBufferOccupy(),
                              1u,
                              "The reused hybrid path should account for one new DRAM batch");
    }
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * \brief Pushout Control Test Suite
 */
static class PushoutControlTestSuite : public TestSuite
{
  public:
    PushoutControlTestSuite()
        : TestSuite("pushout-control", UNIT)
    {
        AddTestCase(new PushoutAdmissionUsesFreeSramTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutAdmissionDropsOnSramExhaustionTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutAdmissionPreservesAqmDropTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutEvictionStaysIdleAboveWatermarkTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutEvictionPrefersLowerPriorityTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutEvictionPrefersLargestQueueWithinPriorityTestCase(),
                    TestCase::QUICK);
        AddTestCase(new PushoutEvictionBreaksTiesByVoqIdTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutEvictionSkipsProtectedQueuesTestCase(), TestCase::QUICK);
        AddTestCase(new PushoutEvictionReusesHybridBatchPathTestCase(), TestCase::QUICK);
    }
} g_pushoutControlTestSuite; ///< the test suite
