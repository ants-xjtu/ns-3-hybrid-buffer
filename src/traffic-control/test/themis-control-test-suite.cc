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

#include "ns3/mac48-address.h"
#include "ns3/memory-system.h"
#include "ns3/packet.h"
#include "ns3/queue-item.h"
#include "ns3/test.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

#define private public
#define protected public
#include "ns3/credit-scheduler.h"
#include "ns3/dram-bundle.h"
#include "ns3/dram-scheduler.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/output-queue-manager.h"
#include "ns3/on-chip-buffer.h"
#include "ns3/themis-admission-control.h"
#include "ns3/themis-virtual-output-queue.h"
#include "ns3/traffic-manager.h"
#include "ns3/traffic-manager-config.h"
#include "ns3/virtual-output-queue-manager.h"
#undef protected
#undef private

using namespace ns3;

namespace
{

class ThemisControlTestItem : public QueueDiscItem
{
  public:
    explicit ThemisControlTestItem(Ptr<Packet> packet)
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

struct BundleSpec
{
    uint32_t size;
    uint32_t port;
    uint32_t tc;
    uint64_t rank;
};

struct BundleData
{
    Ptr<DramBundle> bundle;
    std::vector<Ptr<QueueDiscItem>> items;
};

class ThemisControlFixture
{
  public:
    explicit ThemisControlFixture(TrafficManagerConfig::ThemisVariant themisVariant =
                                      TrafficManagerConfig::ThemisVariant::LEGACY,
                                  uint32_t sramBufferNum = 64,
                                  double themisPortwiseSwapOutAlpha = 8.0,
                                  double themisPortwiseSwapInAlpha = 1.0)
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 2;
        config.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::THEMIS;
        config.themisVariant = themisVariant;
        config.themisPortwiseSwapOutAlpha = themisPortwiseSwapOutAlpha;
        config.themisPortwiseSwapInAlpha = themisPortwiseSwapInAlpha;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        config.sramBufferSize = 256;
        config.sramBufferNum = sramBufferNum;
        config.wcacheChunckSize = 256;
        config.wcacheChunckNum = 16;
        config.dramBufferSize = 1024;
        config.dramBufferNum = 8;
        config.dramChannelNum = 4;

        m_tm = CreateObject<TrafficManager>();
        m_tm->SetConfig(config);
        m_tm->SetNPort(config.nPort);
        m_tm->SetNTrafficClass(config.nTrafficClass);

        std::vector<Ptr<OutputQueueManager>> oqManagers;
        for (uint32_t port = 0; port < config.nPort; ++port)
        {
            Ptr<OutputQueueManager> oqManager = CreateObject<OutputQueueManager>();
            oqManager->SetPortId(port);
            oqManagers.emplace_back(oqManager);
        }
        m_tm->SetOQManager(oqManagers);

        m_tm->m_creditScheduler.resize(config.nPort);
        for (uint32_t port = 0; port < config.nPort; ++port)
        {
            Ptr<LeafNode> leaf = CreateObject<LeafNode>();
            leaf->SetPolicy(ScheduleNode::Policy::RR);
            m_tm->m_creditScheduler[port] = leaf;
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

        Ptr<MemorySystem> memorySystem = CreateObject<MemorySystem>();
        memorySystem->SetNDramChannel(config.dramChannelNum);
        m_offChipBuffer->SetMemorySystem(memorySystem);

        m_scheduler = CreateObject<DramRequestScheduler>();
        m_offChipBuffer->SetDramScheduler(m_scheduler);
        m_scheduler->SetSendRequestCallback(MakeCallback(&ThemisControlFixture::RejectSend, this));

        m_voqManager = CreateObject<VirtualOutputQueueManager>();
        m_voqManager->SetNVOQ(config.nPort * config.nTrafficClass);
        for (uint32_t i = 0; i < m_voqManager->GetNVOQ(); ++i)
        {
            Ptr<ThemisVirtualOutputQueue> voq = CreateObject<ThemisVirtualOutputQueue>();
            voq->SetId(i);
            voq->SetHeadBundleReadRequestCallback(
                MakeCallback(&TrafficManager::RequestThemisHeadBundleRead, PeekPointer(m_tm)));
            m_voqManager->AddInternalQueue(voq);
        }
        m_voqManager->Initialize();
        m_tm->SetVOQManager(m_voqManager);

        m_admission = CreateObject<ThemisAdmissionControl>();
        m_tm->SetAdmissionControl(m_admission);

        m_tm->SetOffChipBuffer(m_offChipBuffer);

        m_tm->AggregateObject(m_onChipBuffer);
        m_tm->AggregateObject(m_offChipBuffer);
        m_tm->AggregateObject(m_voqManager);
        m_tm->AggregateObject(m_admission);
    }

    BundleData CreateBundle(uint32_t bundleId,
                            std::initializer_list<BundleSpec> specs,
                            bool open = false)
    {
        Ptr<DramBundle> bundle = Create<DramBundle>();
        bundle->SetDramBundleId(bundleId);
        bundle->SetBaseAddr(static_cast<uint64_t>(bundleId) * m_offChipBuffer->GetOffChipBufferSize());
        bundle->SetCurrentSize(0);
        bundle->SetWcacheChunckOccupy(0);
        bundle->SetNextOffset(0);
        bundle->SetNextMapOffset(0);
        bundle->SetRank(0);

        BundleData data{bundle, {}};
        bool first = true;
        for (const auto& spec : specs)
        {
            Ptr<Packet> packet = Create<Packet>(spec.size);
            packet->SetTmDstPort(spec.port);
            packet->SetTmTrafficClass(spec.tc);
            packet->SetRank(spec.rank);
            packet->SetLocation(Packet::Location::DRAM);
            packet->SetWcacheChunckOccupy(1);
            packet->SetDramBundleId(bundleId);
            packet->SetDramBundleOffset(bundle->GetNextOffset());

            Ptr<QueueDiscItem> item = Create<ThemisControlTestItem>(packet);
            bundle->AddOneItem(item, m_offChipBuffer->GetWcacheChunckSize(), 1);
            if (first || spec.rank < bundle->GetRank())
            {
                bundle->SetRank(spec.rank);
            }
            data.items.emplace_back(item);
            first = false;
        }

        for (uint32_t offset = 0; offset < bundle->GetNextOffset(); ++offset)
        {
            bundle->SetChannelIdMap(offset, offset % 4);
        }

        m_offChipBuffer->m_allocatedDramBundleBuffer[bundleId] = bundle;
        m_offChipBuffer->m_stats.m_nAllocatedDramBuffer += 1;
        if (m_tm->GetConfig().themisVariant == TrafficManagerConfig::ThemisVariant::PORTWISE)
        {
            NS_ASSERT_MSG(!data.items.empty(),
                          "A portwise Themis test bundle should contain at least one item");
            uint32_t port = data.items.front()->GetPacket()->GetTmDstPort();
            for (const auto& item : data.items)
            {
                NS_ASSERT_MSG(item->GetPacket()->GetTmDstPort() == port,
                              "A portwise Themis bundle must not span destination ports");
            }
            m_tm->InsertThemisHbmBundle(bundle, port);
            if (open)
            {
                m_tm->SetThemisOpenDramBundle(port, bundle);
            }
        }
        else
        {
            m_tm->m_themisHbmIndex.insert(bundle);
            if (open)
            {
                m_tm->SetThemisOpenDramBundle(bundle);
            }
        }

        return data;
    }

    Ptr<QueueDiscItem> CreateItem(uint32_t size, uint32_t port = 0, uint32_t tc = 0) const
    {
        Ptr<Packet> packet = Create<Packet>(size);
        packet->SetTmDstPort(port);
        packet->SetTmTrafficClass(tc);
        return Create<ThemisControlTestItem>(packet);
    }

    Ptr<QueueDiscItem> CreateSramItem(uint32_t size,
                                      uint32_t port,
                                      uint32_t tc,
                                      uint64_t rank) const
    {
        Ptr<QueueDiscItem> item = CreateItem(size, port, tc);
        item->GetPacket()->SetLocation(Packet::Location::SRAM);
        item->GetPacket()->SetSramBufferOccupy(1);
        item->GetPacket()->SetRank(rank);
        return item;
    }

    void BufferSramItemInVoq(Ptr<QueueDiscItem> item)
    {
        uint32_t port = item->GetPacket()->GetTmDstPort();
        uint32_t tc = item->GetPacket()->GetTmTrafficClass();
        Ptr<ThemisVirtualOutputQueue> voq = GetVoq(port, tc);
        NS_ASSERT_MSG(voq != nullptr,
                      "The SRAM test item should map to an existing Themis VOQ");
        bool success = voq->Enqueue(item);
        NS_ASSERT_MSG(success, "Buffering an SRAM test item into the VOQ should succeed");
    }

    void BufferResidentSramItem(Ptr<QueueDiscItem> item)
    {
        BufferSramItemInVoq(item);
        m_onChipBuffer->Write(item);
        m_tm->InsertThemisSramItem(item);
        m_tm->m_stats.nTotalSramBufferedBytes += item->GetSize();
        m_tm->m_stats.nTotalSramBufferedPackets += 1;
        m_tm->m_stats.nTotalBufferedBytes += item->GetSize();
        m_tm->m_stats.nTotalBufferedPackets += 1;
    }

    void BufferDramBundleInVoqs(const BundleData& data)
    {
        std::set<uint32_t> attachedVoqs;
        for (const auto& item : data.items)
        {
            uint32_t port = item->GetPacket()->GetTmDstPort();
            uint32_t tc = item->GetPacket()->GetTmTrafficClass();
            uint32_t voqId = m_tm->MapVOQId(port, tc);
            Ptr<ThemisVirtualOutputQueue> voq = GetVoq(port, tc);
            NS_ASSERT_MSG(voq != nullptr,
                          "The DRAM test item should map to an existing Themis VOQ");
            if (attachedVoqs.insert(voqId).second)
            {
                voq->AttachDramBundle(data.bundle);
                voq->SetDramBundle(data.bundle);
            }
            bool success = voq->Enqueue(item);
            NS_ASSERT_MSG(success, "Buffering a DRAM test item into the VOQ should succeed");
            m_tm->m_stats.nTotalDramBufferedBytes += item->GetSize();
            m_tm->m_stats.nTotalDramBufferedPackets += 1;
            m_tm->m_stats.nTotalBufferedBytes += item->GetSize();
            m_tm->m_stats.nTotalBufferedPackets += 1;
        }
    }

    void ConfigurePortScheduler(uint32_t port, std::initializer_list<uint32_t> trafficClasses)
    {
        Ptr<LeafNode> leaf = CreateObject<LeafNode>();
        leaf->SetPolicy(ScheduleNode::Policy::RR);
        for (uint32_t tc : trafficClasses)
        {
            Ptr<ThemisVirtualOutputQueue> voq = GetVoq(port, tc);
            NS_ASSERT_MSG(voq != nullptr,
                          "The port scheduler should only be configured with existing Themis VOQs");
            leaf->AddChild(voq);
        }
        m_tm->m_creditScheduler.at(port) = leaf;
    }

    Ptr<LeafNode> GetPortScheduler(uint32_t port) const
    {
        return DynamicCast<LeafNode>(m_tm->GetCreditScheduler(port));
    }

    Ptr<ThemisVirtualOutputQueue> GetVoq(uint32_t port, uint32_t tc) const
    {
        return DynamicCast<ThemisVirtualOutputQueue>(m_voqManager->GetInternalQueue(m_tm->MapVOQId(port, tc)));
    }

    void ExhaustDramBundles(uint32_t firstBundleId, uint32_t count)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            CreateBundle(firstBundleId + i, {{128, 0, 0, 100 + i}}, false);
        }
    }

    Ptr<TrafficManager> GetTrafficManager() const
    {
        return m_tm;
    }

    Ptr<DramRequestScheduler> GetScheduler() const
    {
        return m_scheduler;
    }

    Ptr<ThemisAdmissionControl> GetAdmission() const
    {
        return m_admission;
    }

  private:
    bool RejectSend(Ptr<DramRequest>)
    {
        return false;
    }

    Ptr<TrafficManager> m_tm;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<OffChipBuffer> m_offChipBuffer;
    Ptr<DramRequestScheduler> m_scheduler;
    Ptr<VirtualOutputQueueManager> m_voqManager;
    Ptr<ThemisAdmissionControl> m_admission;
};

class ThemisLegacyVariantIsDefaultTestCase : public TestCase
{
  public:
    ThemisLegacyVariantIsDefaultTestCase()
        : TestCase("Themis keeps the legacy global policy as its default variant")
    {
    }

  private:
    void DoRun() override
    {
        TrafficManagerConfig config;

        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(config.themisVariant),
            static_cast<int>(TrafficManagerConfig::ThemisVariant::LEGACY),
            "Themis should remain on the legacy global policy unless portwise mode is selected");
        NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapOutAlpha,
                              4.0,
                              "The portwise swap-out threshold should default to 4R");
        NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapInAlpha,
                              0.125,
                              "The portwise swap-in threshold should default to 0.125R");
    }
};

class ThemisVariantNameConfigurationTestCase : public TestCase
{
  public:
    ThemisVariantNameConfigurationTestCase()
        : TestCase("Themis config accepts the canonical SBM names and parses their thresholds")
    {
    }

  private:
    void DoRun() override
    {
        struct VariantSpec
        {
            const char* name;
            double swapOutAlpha;
            double swapInAlpha;
        };

        const VariantSpec variants[] = {
            {"themis-sbm-o8-i1", 8.0, 1.0},
            {"themis-sbm-o8-i0p5", 8.0, 0.5},
            {"themis-sbm-o8-i0p25", 8.0, 0.25},
            {"themis-sbm-o8-i0p125", 8.0, 0.125},
            {"themis-sbm-o4-i1", 4.0, 1.0},
            {"themis-sbm-o4-i0p5", 4.0, 0.5},
            {"themis-sbm-o4-i0p25", 4.0, 0.25},
            {"themis-sbm-o4-i0p125", 4.0, 0.125},
            {"themis-sbm-o2-i1", 2.0, 1.0},
            {"themis-sbm-o2-i0p5", 2.0, 0.5},
            {"themis-sbm-o2-i0p25", 2.0, 0.25},
            {"themis-sbm-o2-i0p125", 2.0, 0.125},
        };

        for (const auto& expected : variants)
        {
            TrafficManagerConfig config;
            const bool configured = config.ConfigureThemisVariant(expected.name);
            NS_TEST_ASSERT_MSG_EQ(configured, true, "Themis SBM name should be accepted");
            NS_TEST_ASSERT_MSG_EQ(
                static_cast<int>(config.bmPolicy),
                static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::THEMIS),
                "Themis SBM name should select the Themis policy");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                                  static_cast<int>(TrafficManagerConfig::BufferModel::DRAM_DIRECT),
                                  "Themis SBM name should select direct DRAM buffering");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.admissionPolicy),
                                  static_cast<int>(TrafficManagerConfig::AdmissionPolicy::HYBRID),
                                  "Themis SBM name should select hybrid admission");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.themisVariant),
                                  static_cast<int>(TrafficManagerConfig::ThemisVariant::PORTWISE),
                                  "Themis SBM name should select portwise Themis");
            NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapOutAlpha,
                                  expected.swapOutAlpha,
                                  "Themis SBM name should set swap-out alpha");
            NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapInAlpha,
                                  expected.swapInAlpha,
                                  "Themis SBM name should set swap-in alpha");
        }

        TrafficManagerConfig customConfig;
        const bool customConfigured =
            customConfig.ConfigureThemisVariant("THEMIS-SBM-O12P5-I0P0625");
        NS_TEST_ASSERT_MSG_EQ(customConfigured,
                              true,
                              "Themis SBM names should be case-insensitive");
        NS_TEST_ASSERT_MSG_EQ(customConfig.themisPortwiseSwapOutAlpha,
                              12.5,
                              "Custom p-encoded swap-out alpha should be parsed");
        NS_TEST_ASSERT_MSG_EQ(customConfig.themisPortwiseSwapInAlpha,
                              0.0625,
                              "Custom p-encoded swap-in alpha should be parsed");

        TrafficManagerConfig legacyConfig;
        const bool legacyConfigured = legacyConfig.ConfigureThemisVariant("THEMIS");
        NS_TEST_ASSERT_MSG_EQ(legacyConfigured,
                              true,
                              "The legacy Themis name should remain case-insensitive");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(legacyConfig.themisVariant),
                              static_cast<int>(TrafficManagerConfig::ThemisVariant::LEGACY),
                              "The legacy Themis name should select the legacy policy");
    }
};

class ThemisVariantNameRejectionTestCase : public TestCase
{
  public:
    ThemisVariantNameRejectionTestCase()
        : TestCase("Themis config rejects legacy and malformed SBM names without side effects")
    {
    }

  private:
    void DoRun() override
    {
        TrafficManagerConfig config;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
        config.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        config.themisVariant = TrafficManagerConfig::ThemisVariant::PORTWISE;
        config.themisPortwiseSwapOutAlpha = 17.0;
        config.themisPortwiseSwapInAlpha = 3.0;

        const std::vector<std::string> invalidNames = {
            "themis-portwise",
            "pw-o4-i0p125",
            "themis-sbm-o4-i.125",
            "themis-sbm-o+4-i0p125",
            "themis-sbm-o4-i1e-1",
            "themis-sbm-o4-i0p125-trailing",
            "themis-sbm-o4-i",
            "themis-sbm-o4p-i0p125",
            "themis-sbm-o0-i0p125",
            "themis-sbm-o4-i0",
            "themis-sbm-o4-i4",
            "themis-sbm-o1-i2",
            std::string("themis-sbm-o") + std::string(400, '9') + "-i0p125",
        };

        for (const auto& name : invalidNames)
        {
            const bool configured = config.ConfigureThemisVariant(name);
            NS_TEST_ASSERT_MSG_EQ(configured, false, "Invalid Themis name should be rejected");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bmPolicy),
                                  static_cast<int>(TrafficManagerConfig::BufferManagerPolicy::DT),
                                  "Rejected Themis name must not change BM policy");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.bufferModel),
                                  static_cast<int>(TrafficManagerConfig::BufferModel::SRAM_ONLY),
                                  "Rejected Themis name must not change buffer model");
            NS_TEST_ASSERT_MSG_EQ(
                static_cast<int>(config.admissionPolicy),
                static_cast<int>(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY),
                "Rejected Themis name must not change admission policy");
            NS_TEST_ASSERT_MSG_EQ(static_cast<int>(config.themisVariant),
                                  static_cast<int>(TrafficManagerConfig::ThemisVariant::PORTWISE),
                                  "Rejected Themis name must not change Themis variant");
            NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapOutAlpha,
                                  17.0,
                                  "Rejected Themis name must not change swap-out alpha");
            NS_TEST_ASSERT_MSG_EQ(config.themisPortwiseSwapInAlpha,
                                  3.0,
                                  "Rejected Themis name must not change swap-in alpha");
        }
    }
};

class ThemisPortwiseThresholdAggregatesTrafficClassesTestCase : public TestCase
{
  public:
    ThemisPortwiseThresholdAggregatesTrafficClassesTestCase()
        : TestCase("Themis portwise 8R swap-out threshold aggregates all traffic classes per port")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::PORTWISE, 16, 8.0, 1.0);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        for (uint32_t i = 0; i < 9; ++i)
        {
            fixture.BufferResidentSramItem(fixture.CreateSramItem(256, 0, i % 2, 100 + i));
        }
        for (uint32_t i = 0; i < 6; ++i)
        {
            fixture.BufferResidentSramItem(fixture.CreateSramItem(256, 1, i % 2, 200 + i));
        }

        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortwiseStates.at(0).sramIndex.size(),
                              9u,
                              "Port 0 should aggregate SRAM residents from both traffic classes");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortwiseStates.at(1).sramIndex.size(),
                              6u,
                              "Port 1 should aggregate SRAM residents from both traffic classes");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNFreeOnChipBuffer(),
                              1u,
                              "The threshold setup should leave exactly one SRAM block free");
        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapOut(0),
                              true,
                              "Port 0 occupancy of 9 blocks should exceed 8R when R is one block");
        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapOut(1),
                              false,
                              "Port 1 occupancy of 6 blocks should remain below 8R");
        NS_TEST_ASSERT_MSG_EQ(
            tm->ShouldStartThemisMigration(),
            true,
            "The unified migration entry point should observe the port 0 trigger");
    }
};

class ThemisPortwiseSwapOutSelectsTriggeredPortTestCase : public TestCase
{
  public:
    ThemisPortwiseSwapOutSelectsTriggeredPortTestCase()
        : TestCase("Themis portwise swap-out selects the triggering port's maximum ranks only")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::PORTWISE, 16, 8.0, 1.0);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<QueueDiscItem> port0Max;
        Ptr<QueueDiscItem> port1Max;

        for (uint32_t i = 0; i < 9; ++i)
        {
            Ptr<QueueDiscItem> item = fixture.CreateSramItem(256, 0, i % 2, 100 + i);
            fixture.BufferResidentSramItem(item);
            port0Max = item;
        }
        for (uint32_t i = 0; i < 6; ++i)
        {
            Ptr<QueueDiscItem> item = fixture.CreateSramItem(256, 1, i % 2, 1000 + i);
            fixture.BufferResidentSramItem(item);
            port1Max = item;
        }

        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapOut(0),
                              true,
                              "Port 0 should be the portwise swap-out trigger");
        tm->StartThemisSwapOut(0);

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(port0Max->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::DRAM),
                              "The triggering port's maximum-rank packet should move to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(port1Max->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "A larger rank on another port must remain in SRAM");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortwiseStates.at(0).hbmIndex.size(),
                              1u,
                              "Swap-out should create one bundle for the triggering port");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortwiseStates.at(1).hbmIndex.empty(),
                              true,
                              "Swap-out should not create a bundle for another port");
        Ptr<DramBundle> bundle = *tm->m_themisPortwiseStates.at(0).hbmIndex.begin();
        for (const auto& item : bundle->GetItems())
        {
            NS_TEST_ASSERT_MSG_EQ(
                item->GetPacket()->GetTmDstPort(),
                0u,
                "A portwise swap-out bundle must contain only the triggering port");
        }
    }
};

class ThemisPortwiseSwapInSelectsLocalMinimumRankTestCase : public TestCase
{
  public:
    ThemisPortwiseSwapInSelectsLocalMinimumRankTestCase()
        : TestCase(
              "Themis portwise swap-in selects the local minimum-rank bundle when Qp is below R")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::PORTWISE, 16, 8.0, 1.0);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        for (uint32_t i = 0; i < 2; ++i)
        {
            fixture.BufferResidentSramItem(fixture.CreateSramItem(256, 0, i, 100 + i));
        }
        for (uint32_t i = 0; i < 8; ++i)
        {
            fixture.BufferResidentSramItem(fixture.CreateSramItem(256, 1, i % 2, 200 + i));
        }

        fixture.CreateBundle(50, {{128, 0, 0, 20}}, false);
        fixture.CreateBundle(51, {{128, 0, 1, 10}}, false);
        fixture.CreateBundle(52, {{128, 1, 0, 1}}, false);

        NS_TEST_ASSERT_MSG_EQ(tm->GetNFreeOnChipBuffer(),
                              6u,
                              "The swap-in setup should leave six SRAM blocks free");
        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapIn(0),
                              true,
                              "Port 0 occupancy of two blocks should be below R of six blocks");
        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapIn(1),
                              false,
                              "Port 1 occupancy of eight blocks should not be below R");
        NS_TEST_ASSERT_MSG_EQ(tm->GetThemisHbmMinRank(0),
                              10u,
                              "Port 0 should expose its own minimum bundle rank");
        NS_TEST_ASSERT_MSG_EQ(tm->GetThemisHbmMinRank(1),
                              1u,
                              "Port 1's smaller rank should remain isolated from port 0");

        tm->StartThemisSwapIn(0);

        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(51u),
                              1u,
                              "Port 0 should read back its own minimum-rank bundle");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(52u),
                              0u,
                              "Port 0 swap-in must not select another port's smaller-rank bundle");
    }
};

class ThemisPortwiseOpenBundleIsPerPortTestCase : public TestCase
{
  public:
    ThemisPortwiseOpenBundleIsPerPortTestCase()
        : TestCase("Themis portwise DRAM admission keeps a separate open bundle per port")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::PORTWISE);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<QueueDiscItem> port0Item = fixture.CreateItem(128, 0, 0);
        Ptr<QueueDiscItem> port1Item = fixture.CreateItem(128, 1, 0);
        port0Item->GetPacket()->SetRank(10);
        port1Item->GetPacket()->SetRank(20);
        port0Item->GetPacket()->SetWcacheChunckOccupy(1);
        port1Item->GetPacket()->SetWcacheChunckOccupy(1);

        tm->PacketAdmissionChecked(port0Item,
                                   {AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
                                    AdmissionControl::DropClass::NONE});
        Ptr<DramBundle> port0Bundle = tm->GetThemisOpenDramBundle(0);
        tm->PacketAdmissionChecked(port1Item,
                                   {AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
                                    AdmissionControl::DropClass::NONE});
        Ptr<DramBundle> port1Bundle = tm->GetThemisOpenDramBundle(1);

        NS_TEST_ASSERT_MSG_NE(port0Bundle,
                              nullptr,
                              "Port 0 DRAM admission should create an open bundle");
        NS_TEST_ASSERT_MSG_NE(port1Bundle,
                              nullptr,
                              "Port 1 DRAM admission should create an open bundle");
        NS_TEST_ASSERT_MSG_NE(port0Bundle,
                              port1Bundle,
                              "Different ports must not share a portwise open bundle");
        NS_TEST_ASSERT_MSG_EQ(port0Bundle->GetItems().size(),
                              1u,
                              "Port 0's open bundle should contain only its admitted packet");
        NS_TEST_ASSERT_MSG_EQ(port1Bundle->GetItems().size(),
                              1u,
                              "Port 1's open bundle should contain only its admitted packet");
        NS_TEST_ASSERT_MSG_EQ(port0Bundle->GetItems().front(),
                              port0Item,
                              "Port 0's packet should remain in port 0's open bundle");
        NS_TEST_ASSERT_MSG_EQ(port1Bundle->GetItems().front(),
                              port1Item,
                              "Port 1's packet should remain in port 1's open bundle");
    }
};

class ThemisHeadReadbackSealsOpenBundleTestCase : public TestCase
{
  public:
    ThemisHeadReadbackSealsOpenBundleTestCase()
        : TestCase("Themis head readback seals the current open DRAM bundle")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData openBundle = fixture.CreateBundle(1, {{128, 0, 0, 10}}, true);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        bool started = tm->RequestThemisHeadBundleRead(openBundle.items.front());

        NS_TEST_ASSERT_MSG_EQ(started, true, "Head readback should start for the current open bundle");
        NS_TEST_ASSERT_MSG_EQ(tm->GetThemisOpenDramBundle(),
                              nullptr,
                              "Head readback should seal the open Themis bundle before reading it");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(1u),
                              1u,
                              "Sealed head bundle should enter the inflight readback map");
        bool removedFromHbmIndex =
            std::find(tm->m_themisHbmIndex.begin(),
                      tm->m_themisHbmIndex.end(),
                      openBundle.bundle) == tm->m_themisHbmIndex.end();
        NS_TEST_ASSERT_MSG_EQ(removedFromHbmIndex,
                              true,
                              "Readback should remove the sealed head bundle from the HBM index");
        NS_TEST_ASSERT_MSG_EQ(fixture.GetScheduler()->GetNTotalReceivedReadPackets(),
                              1u,
                              "Head readback should enqueue one read packet for the sealed bundle");
    }
};

class ThemisHeadReadbackDeduplicatesInflightBundleTestCase : public TestCase
{
  public:
    ThemisHeadReadbackDeduplicatesInflightBundleTestCase()
        : TestCase("Themis head readback does not issue duplicate reads for an inflight bundle")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData openBundle = fixture.CreateBundle(2, {{128, 0, 0, 10}, {128, 1, 0, 11}}, true);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        bool firstStarted = tm->RequestThemisHeadBundleRead(openBundle.items[0]);
        uint64_t readsAfterFirstRequest = fixture.GetScheduler()->GetNTotalReceivedReadPackets();
        bool secondStarted = tm->RequestThemisHeadBundleRead(openBundle.items[1]);

        NS_TEST_ASSERT_MSG_EQ(firstStarted, true, "The first head readback request should start the inflight bundle read");
        NS_TEST_ASSERT_MSG_EQ(secondStarted, true, "A duplicate head readback request should still block the second port on the inflight bundle");

        NS_TEST_ASSERT_MSG_EQ(fixture.GetScheduler()->GetNTotalReceivedReadPackets(),
                              readsAfterFirstRequest,
                              "A second head request for the same inflight bundle should not reissue DRAM reads");
        auto inflight = tm->m_themisReadbackBundles.find(2u);
        bool inflightFound = inflight != tm->m_themisReadbackBundles.end();
        NS_TEST_ASSERT_MSG_EQ(inflightFound,
                              true,
                              "The bundle should still be tracked as inflight after the duplicate request");
        NS_TEST_ASSERT_MSG_EQ(inflight->second.waitingPorts.count(0u),
                              1u,
                              "The original requesting port should remain in the waiting-port set");
        NS_TEST_ASSERT_MSG_EQ(inflight->second.waitingPorts.count(1u),
                              1u,
                              "A duplicate request should add the new waiting port instead of starting another readback");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              true,
                              "The original requesting port should remain blocked on the inflight head bundle");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[1].blocked,
                              true,
                              "A duplicate head request should block the second requesting port on the same inflight bundle");
    }
};

class ThemisSwapInPrefersClosedBundleTestCase : public TestCase
{
  public:
    ThemisSwapInPrefersClosedBundleTestCase()
        : TestCase("Themis low-watermark swap-in prefers a closed bundle over sealing the current open bundle")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData openBundle = fixture.CreateBundle(3, {{128, 0, 0, 1}}, true);
        BundleData closedBundle = fixture.CreateBundle(4, {{128, 1, 0, 20}}, false);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapIn(),
                              true,
                              "Swap-in should still be eligible when a closed bundle is available below the SRAM low watermark");

        tm->StartThemisSwapIn();

        NS_TEST_ASSERT_MSG_EQ(tm->GetThemisOpenDramBundle(),
                              openBundle.bundle,
                              "Closed-bundle swap-in should not seal the current open bundle when a closed candidate exists");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(4u),
                              1u,
                              "Swap-in should select the closed bundle for readback first");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(3u),
                              0u,
                              "The open bundle should stay out of the inflight map while a closed bundle is available");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              false,
                              "Low-watermark swap-in should not block port 0");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[1].blocked,
                              false,
                              "Low-watermark swap-in should not block port 1");
    }
};

class ThemisSwapInFallsBackToOpenBundleTestCase : public TestCase
{
  public:
    ThemisSwapInFallsBackToOpenBundleTestCase()
        : TestCase("Themis low-watermark swap-in seals the open bundle when it is the only readable candidate")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData openBundle = fixture.CreateBundle(5, {{128, 0, 0, 7}}, true);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapIn(),
                              true,
                              "Swap-in should treat the current open bundle as a fallback candidate when no closed bundle exists");

        tm->StartThemisSwapIn();

        NS_TEST_ASSERT_MSG_EQ(tm->GetThemisOpenDramBundle(),
                              nullptr,
                              "Fallback swap-in should seal the only open bundle before starting readback");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(5u),
                              1u,
                              "The sealed fallback bundle should enter the inflight map");
        NS_TEST_ASSERT_MSG_EQ(fixture.GetScheduler()->GetNTotalReceivedReadPackets(),
                              1u,
                              "Fallback swap-in should enqueue DRAM reads for the sealed open bundle");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              false,
                              "Fallback low-watermark swap-in should not block port 0");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[1].blocked,
                              false,
                              "Fallback low-watermark swap-in should not block port 1");
    }
};

class ThemisSchedulerBlocksOnHeadReadbackTestCase : public TestCase
{
  public:
    ThemisSchedulerBlocksOnHeadReadbackTestCase()
        : TestCase("Themis head readback blocks the current port scheduler instead of advancing to another VOQ")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(6, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        fixture.BufferSramItemInVoq(fixture.CreateSramItem(128, 0, 1, 20));
        fixture.ConfigurePortScheduler(0, {0, 1});

        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<LeafNode> leaf = fixture.GetPortScheduler(0);
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);
        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        bool ok = tm->GetCreditScheduler(0)->Schedule(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok,
                              false,
                              "A head readback should stop the current port schedule instead of dequeuing another VOQ");
        NS_TEST_ASSERT_MSG_EQ(items.empty(),
                              true,
                              "A blocked head readback should not return any dequeued items in the same credit round");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(6u),
                              1u,
                              "The head DRAM bundle should enter the inflight readback map");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              true,
                              "The requesting port should become blocked while the head bundle readback is inflight");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].bundleId,
                              6u,
                              "The blocked port should remember which head bundle it is waiting for");
        NS_TEST_ASSERT_MSG_EQ(leaf->m_rrIndex,
                              0u,
                              "Round-robin scheduling should not advance past the blocked head VOQ");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "The first DRAM miss should count once");

        uint32_t followUpCredit = 4096;
        tm->CreditReceived(0, followUpCredit);
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "Credit ignored by the blocked port must not recount the DRAM miss");
    }
};

class ThemisBlockedPortIgnoresCreditTestCase : public TestCase
{
  public:
    ThemisBlockedPortIgnoresCreditTestCase()
        : TestCase("Themis ignores follow-up credit on a port that is already blocked on a head readback")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(7, {{128, 0, 0, 10}}, false);
        fixture.BufferSramItemInVoq(fixture.CreateSramItem(128, 0, 1, 20));
        fixture.ConfigurePortScheduler(0, {0, 1});

        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        bool started = tm->RequestThemisHeadBundleRead(dramBundle.items.front());
        Ptr<LeafNode> leaf = fixture.GetPortScheduler(0);
        uint64_t readsBeforeCredit = fixture.GetScheduler()->GetNTotalReceivedReadPackets();
        uint32_t credit = 4096;

        tm->CreditReceived(0, credit);

        NS_TEST_ASSERT_MSG_EQ(started,
                              true,
                              "The initial head readback request should block the port");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              true,
                              "The port should remain blocked until the head readback completes");
        NS_TEST_ASSERT_MSG_EQ(fixture.GetScheduler()->GetNTotalReceivedReadPackets(),
                              readsBeforeCredit,
                              "Follow-up credit should not trigger another DRAM read while the port is blocked");
        NS_TEST_ASSERT_MSG_EQ(leaf->m_rrIndex,
                              0u,
                              "Ignoring blocked-port credit should leave the round-robin pointer unchanged");
        NS_TEST_ASSERT_MSG_EQ(credit,
                              4096u,
                              "Ignoring blocked-port credit should leave the credit budget untouched");
    }
};

class ThemisHeadReadbackCompletionUnblocksPortTestCase : public TestCase
{
  public:
    ThemisHeadReadbackCompletionUnblocksPortTestCase()
        : TestCase("Themis unblocks waiting ports when a head readback bundle completes")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(8, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        bool started = tm->RequestThemisHeadBundleRead(dramBundle.items.front());
        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        NS_TEST_ASSERT_MSG_EQ(started,
                              true,
                              "The head readback should start before completion is processed");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              false,
                              "Completing the head readback should unblock the waiting port");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(8u),
                              0u,
                              "A completed head readback bundle should leave the inflight map");
        bool movedToSram =
            dramBundle.items.front()->GetPacket()->GetLocation() == Packet::Location::SRAM;
        NS_TEST_ASSERT_MSG_EQ(movedToSram,
                              true,
                              "A completed head readback packet should be moved back into SRAM");
    }
};

class ThemisSwapInInflightHeadRequestUnblocksPortTestCase : public TestCase
{
  public:
    ThemisSwapInInflightHeadRequestUnblocksPortTestCase()
        : TestCase("Themis unblocks a port that joins an inflight low-watermark swap-in as a head waiter")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(9, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();

        tm->StartThemisSwapIn();
        uint64_t readsAfterSwapIn = fixture.GetScheduler()->GetNTotalReceivedReadPackets();
        bool joinedInflight = tm->RequestThemisHeadBundleRead(dramBundle.items.front());

        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(9u),
                              1u,
                              "The low-watermark swap-in should place the bundle into the inflight readback map");
        NS_TEST_ASSERT_MSG_EQ(joinedInflight,
                              true,
                              "A later head request should attach to the inflight swap-in bundle");
        NS_TEST_ASSERT_MSG_EQ(fixture.GetScheduler()->GetNTotalReceivedReadPackets(),
                              readsAfterSwapIn,
                              "Joining an inflight swap-in should not issue duplicate DRAM reads");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              true,
                              "A head waiter on an inflight swap-in should block the port");

        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPortBlocks[0].blocked,
                              false,
                              "Completing the inflight swap-in should unblock the waiting port");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisReadbackBundles.count(9u),
                              0u,
                              "A completed inflight swap-in bundle should leave the readback map");
        bool movedToSram =
            dramBundle.items.front()->GetPacket()->GetLocation() == Packet::Location::SRAM;
        NS_TEST_ASSERT_MSG_EQ(movedToSram,
                              true,
                              "A completed inflight swap-in packet should still be moved back into SRAM");
    }
};

class ThemisHeadReadbackProtectsHeadFromOverflowTestCase : public TestCase
{
  public:
    ThemisHeadReadbackProtectsHeadFromOverflowTestCase()
        : TestCase("Themis protects a demand-readback head from incoming overflow drops")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::LEGACY, 1);
        BundleData dramBundle = fixture.CreateBundle(10, {{128, 0, 0, 100}, {128, 0, 0, 1}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<QueueDiscItem> head = dramBundle.items.front();
        Ptr<QueueDiscItem> other = dramBundle.items.back();

        bool started = tm->RequestThemisHeadBundleRead(head);

        NS_TEST_ASSERT_MSG_EQ(started, true, "The demand readback should start for the VOQ head");
        auto inflight = tm->m_themisReadbackBundles.find(dramBundle.bundle->GetDramBundleId());
        bool inflightFound = inflight != tm->m_themisReadbackBundles.end();
        NS_TEST_ASSERT_MSG_EQ(inflightFound,
                              true,
                              "The demand readback should remain tracked until completion");
        NS_TEST_ASSERT_MSG_EQ(inflight->second.protectedHeadItems.count(head),
                              1u,
                              "The demand-readback head should be recorded as protected");

        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(head->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "The protected demand-readback head must survive SRAM overflow");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(other->GetPacket()->GetLocation()),
            static_cast<int>(Packet::Location::NOTINBUFFER),
            "A better-ranked non-head item should be dropped to preserve the head");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramBufferedPackets(),
                              1u,
                              "Only the protected head should be admitted to SRAM");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDramDroppedPackets(),
                              1u,
                              "The unprotected incoming item should count as a DRAM drop");
    }
};

class ThemisLowWatermarkReadbackDoesNotProtectHeadTestCase : public TestCase
{
  public:
    ThemisLowWatermarkReadbackDoesNotProtectHeadTestCase()
        : TestCase("Themis low-watermark readback does not protect the VOQ head from overflow")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::LEGACY, 1);
        BundleData dramBundle = fixture.CreateBundle(11, {{128, 0, 0, 100}, {128, 0, 0, 1}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<QueueDiscItem> head = dramBundle.items.front();
        Ptr<QueueDiscItem> better = dramBundle.items.back();

        tm->StartThemisSwapIn();

        auto inflight = tm->m_themisReadbackBundles.find(dramBundle.bundle->GetDramBundleId());
        bool inflightFound = inflight != tm->m_themisReadbackBundles.end();
        NS_TEST_ASSERT_MSG_EQ(inflightFound,
                              true,
                              "The low-watermark readback should remain tracked until completion");
        NS_TEST_ASSERT_MSG_EQ(inflight->second.protectedHeadItems.empty(),
                              true,
                              "Low-watermark readback should not record a protected head");

        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(head->GetPacket()->GetLocation()),
            static_cast<int>(Packet::Location::NOTINBUFFER),
            "A low-watermark readback head may be selected as the overflow victim");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(better->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "The better-ranked item should survive low-watermark overflow");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramBufferedPackets(),
                              1u,
                              "Low-watermark readback should admit only the better-ranked item");
        NS_TEST_ASSERT_MSG_EQ(
            tm->GetNTotalDramDroppedPackets(),
            1u,
            "The dropped low-watermark incoming item should count as a DRAM drop");
    }
};

class ThemisPendingHeadSurvivesLaterReadbackAndSwapOutTestCase : public TestCase
{
  public:
    ThemisPendingHeadSurvivesLaterReadbackAndSwapOutTestCase()
        : TestCase("Themis keeps a readback head protected until its actual dequeue")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture(TrafficManagerConfig::ThemisVariant::LEGACY, 1);
        BundleData firstBundle = fixture.CreateBundle(12, {{256, 0, 0, 100}}, false);
        fixture.BufferDramBundleInVoqs(firstBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);
        Ptr<QueueDiscItem> head = firstBundle.items.front();

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        NS_TEST_ASSERT_MSG_EQ(voq->Dequeue(credit, items),
                              true,
                              "The demand head should trigger its initial readback");
        tm->OnThemisBundleReadComplete(firstBundle.bundle, firstBundle.items);

        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPendingHeadItems.count(head),
                              1u,
                              "The demand head should remain pending after readback");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(head->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "The demand head should be in SRAM while waiting for dequeue");

        BundleData laterBundle = fixture.CreateBundle(13, {{256, 0, 0, 1}}, false);
        fixture.BufferDramBundleInVoqs(laterBundle);
        bool started = tm->StartThemisBundleReadback(
            laterBundle.bundle, TrafficManager::ThemisReadReason::LOW_WATERMARK_SWAP_IN, {});
        NS_TEST_ASSERT_MSG_EQ(started, true, "A later bundle readback should start");
        tm->OnThemisBundleReadComplete(laterBundle.bundle, laterBundle.items);

        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(head->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "A later readback must not drop the pending demand head");
        NS_TEST_ASSERT_MSG_EQ(
            static_cast<int>(laterBundle.items.front()->GetPacket()->GetLocation()),
            static_cast<int>(Packet::Location::NOTINBUFFER),
            "The later incoming item should be dropped when the pending head occupies SRAM");
        NS_TEST_ASSERT_MSG_EQ(tm->ShouldStartThemisSwapOut(),
                              false,
                              "Swap-out should not be considered when only the pending head is resident");

        tm->StartThemisSwapOut();
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(head->GetPacket()->GetLocation()),
                              static_cast<int>(Packet::Location::SRAM),
                              "Swap-out must skip the pending demand head");
    }
};

class ThemisRepeatedHeadReadbackCountsOneDramObservationTestCase : public TestCase
{
  public:
    ThemisRepeatedHeadReadbackCountsOneDramObservationTestCase()
        : TestCase("Themis counts one DRAM observation when a head joins an inflight readback")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(14, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);
        Ptr<QueueDiscItem> head = dramBundle.items.front();

        tm->StartThemisSwapIn();

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        NS_TEST_ASSERT_MSG_EQ(voq->Dequeue(credit, items),
                              true,
                              "A head joining an inflight prefetch should request readback");
        NS_TEST_ASSERT_MSG_EQ(items.empty(),
                              true,
                              "The inflight readback sentinel should return no item");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "Joining an inflight readback should count one DRAM observation");
        NS_TEST_ASSERT_MSG_EQ(tm->m_themisPendingHeadItems.count(head),
                              1u,
                              "The joined head should be tracked as pending");

        credit = 4096;
        items.clear();
        NS_TEST_ASSERT_MSG_EQ(voq->Dequeue(credit, items),
                              true,
                              "A repeated request should still observe the inflight readback");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "Repeated requests for one head must not recount DRAM");
    }
};

class ThemisSramHitRateUsesTotalSramDequeuesTestCase : public TestCase
{
  public:
    ThemisSramHitRateUsesTotalSramDequeuesTestCase()
        : TestCase("Themis SRAM hit rate uses actual SRAM dequeues as its denominator")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);

        voq->m_stats.nSramUniqueDequeuedPackets = 100;
        voq->m_stats.nDramUniqueDequeuedPackets = 20;
        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  0.8,
                                  1e-12,
                                  "100 SRAM dequeues and 20 DRAM observations should yield 0.8");

        voq->m_stats.nSramUniqueDequeuedPackets = 0;
        voq->m_stats.nDramUniqueDequeuedPackets = 0;
        NS_TEST_ASSERT_MSG_EQ(std::isnan(voq->GetSramHitRate()),
                              true,
                              "Themis hit rate should be NaN without an actual SRAM dequeue");

        voq->m_stats.nSramUniqueDequeuedPackets = 10;
        voq->m_stats.nDramUniqueDequeuedPackets = 11;
        NS_TEST_ASSERT_MSG_EQ(std::isnan(voq->GetSramHitRate()),
                              true,
                              "Themis hit rate should be NaN while DRAM observations exceed SRAM dequeues");
    }
};

class ThemisUniqueSramDequeueCountsUidOnceTestCase : public TestCase
{
  public:
    ThemisUniqueSramDequeueCountsUidOnceTestCase()
        : TestCase("Themis counts a directly dequeued SRAM packet once by packet UID")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);
        fixture.BufferSramItemInVoq(fixture.CreateSramItem(128, 0, 0, 10));

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        bool ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "Direct SRAM dequeue should succeed");
        NS_TEST_ASSERT_MSG_EQ(items.size(), 1u, "Direct SRAM dequeue should return exactly one item");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              1u,
                              "A directly dequeued SRAM packet should count once on the SRAM side");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "A directly dequeued SRAM packet should not count on the DRAM side");
        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  1.0,
                                  1e-12,
                                  "A directly dequeued SRAM packet should have a 1.0 hit rate");
    }
};

class ThemisDramMissThenSramHitCountsBothTestCase : public TestCase
{
  public:
    ThemisDramMissThenSramHitCountsBothTestCase()
        : TestCase("Themis counts a DRAM miss and the later SRAM hit")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(31, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        bool blocked = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(blocked, true, "The DRAM queue head should trigger a readback sentinel");
        NS_TEST_ASSERT_MSG_EQ(items.empty(), true, "The DRAM sentinel should not return dequeued items yet");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNTotalDequeuedPackets(),
                              0u,
                              "The DRAM sentinel should not count as an actual packet dequeue");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              0u,
                              "The DRAM miss should not count as an SRAM hit");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "The first DRAM miss should count once");
        NS_TEST_ASSERT_MSG_EQ(std::isnan(voq->GetSramHitRate()),
                              true,
                              "The in-flight DRAM miss should not produce a hit rate yet");

        fixture.GetTrafficManager()->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        credit = 4096;
        items.clear();
        bool ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "The read back packet should dequeue successfully from SRAM");
        NS_TEST_ASSERT_MSG_EQ(items.size(), 1u, "The read back packet should return as one dequeued item");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              1u,
                              "The credit after readback should count as an SRAM hit");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "The original DRAM miss should remain counted once");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNTotalDequeuedPackets(),
                              1u,
                              "Only the actual SRAM removal should count as a packet dequeue");
        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  0.0,
                                  1e-12,
                                  "One DRAM miss followed by one SRAM dequeue should have a 0.0 hit rate");
    }
};

class ThemisLowWatermarkReadbackCountsAsSramDequeueTestCase : public TestCase
{
  public:
    ThemisLowWatermarkReadbackCountsAsSramDequeueTestCase()
        : TestCase("Themis classifies low-watermark-prefetched items at SRAM credit dequeue")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(33, {{128, 0, 0, 10}, {128, 0, 0, 20}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);

        tm->StartThemisSwapIn();
        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);

        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "Low-watermark readback should not count as a DRAM credit dequeue");

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        bool ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "The first prefetched packet should dequeue");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              1u,
                              "Credit should classify the prefetched packet as an SRAM dequeue");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "Low-watermark history must not classify the packet as DRAM");

        credit = 4096;
        items.clear();
        ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "The second prefetched packet should dequeue");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              2u,
                              "Both prefetched packets should count as SRAM credit dequeues");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "No credit operation selected a DRAM head");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNTotalDequeuedPackets(),
                              2u,
                              "Both prefetched packets should count as actual dequeues");
        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  1.0,
                                  1e-12,
                                  "Low-watermark-prefetched packets should have a 1.0 hit rate");
    }
};

class ThemisHeadReadbackDropKeepsDramCreditCountTestCase : public TestCase
{
  public:
    ThemisHeadReadbackDropKeepsDramCreditCountTestCase()
        : TestCase("Themis counts a DRAM head when credit triggers its readback")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        BundleData dramBundle = fixture.CreateBundle(34, {{128, 0, 0, 10}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);

        uint32_t credit = 4096;
        std::vector<Ptr<QueueDiscItem>> items;
        bool blocked = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(blocked, true, "The DRAM head should trigger readback");
        NS_TEST_ASSERT_MSG_EQ(items.empty(), true, "The readback sentinel should return no item");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "The DRAM count should advance when credit selects the DRAM head");

        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);
        tm->DropThemisBufferedSramItem(dramBundle.items.front());

        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "A later drop must not roll back the credit-triggered DRAM count");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              0u,
                              "The read-back packet was never selected by credit from SRAM");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNTotalDequeuedPackets(),
                              0u,
                              "The readback sentinel is not an actual packet removal");
        NS_TEST_ASSERT_MSG_EQ(std::isnan(voq->GetSramHitRate()),
                              true,
                              "A DRAM miss without an SRAM dequeue has no valid hit rate");
    }
};

class ThemisUniqueDequeueCountsIgnoreFailedAttemptsAndTrackDistinctUidsTestCase
    : public TestCase
{
  public:
    ThemisUniqueDequeueCountsIgnoreFailedAttemptsAndTrackDistinctUidsTestCase()
        : TestCase("Themis unique dequeue counts ignore failed attempts and classify distinct packet UIDs by first medium")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<ThemisVirtualOutputQueue> voq = fixture.GetVoq(0, 0);
        fixture.BufferSramItemInVoq(fixture.CreateSramItem(128, 0, 0, 10));

        uint32_t credit = 64;
        std::vector<Ptr<QueueDiscItem>> items;
        bool ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, false, "Insufficient credit should fail before dequeueing the SRAM head");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              0u,
                              "A failed dequeue attempt should not change the SRAM unique dequeue count");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "A failed dequeue attempt should not change the DRAM unique dequeue count");

        credit = 4096;
        ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "The queued SRAM packet should dequeue once enough credit is available");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              1u,
                              "The first successful SRAM dequeue should contribute one unique SRAM UID");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              0u,
                              "No DRAM dequeue should have been counted yet");

        BundleData dramBundle = fixture.CreateBundle(32, {{128, 0, 0, 20}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);

        credit = 4096;
        items.clear();
        bool blocked = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(blocked, true, "A new DRAM head should still trigger a readback sentinel");
        NS_TEST_ASSERT_MSG_EQ(items.empty(), true, "The DRAM sentinel should not return items immediately");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              1u,
                              "The earlier SRAM dequeue should remain counted");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "A distinct UID first seen in DRAM should add one DRAM unique dequeue");

        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  0.0,
                                  1e-12,
                                  "One actual SRAM dequeue and one in-flight DRAM miss should yield 0.0");

        tm->OnThemisBundleReadComplete(dramBundle.bundle, dramBundle.items);
        credit = 4096;
        items.clear();
        ok = voq->Dequeue(credit, items);

        NS_TEST_ASSERT_MSG_EQ(ok, true, "The readback packet should eventually dequeue from SRAM");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNSramUniqueDequeuedPackets(),
                              2u,
                              "The readback packet should add one actual SRAM dequeue");
        NS_TEST_ASSERT_MSG_EQ(voq->GetNDramUniqueDequeuedPackets(),
                              1u,
                              "The readback packet should retain its one DRAM observation");
        NS_TEST_ASSERT_MSG_EQ_TOL(voq->GetSramHitRate(),
                                  0.5,
                                  1e-12,
                                  "Two actual SRAM dequeues and one DRAM observation should yield 0.5");
    }
};

class ThemisAdmissionDropsWhenOpenBundleCannotFitAndNoFreeBundleTestCase : public TestCase
{
  public:
    ThemisAdmissionDropsWhenOpenBundleCannotFitAndNoFreeBundleTestCase()
        : TestCase("Themis admission drops when the open bundle cannot fit the packet and no free DRAM bundle exists")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        fixture.CreateBundle(10, {{128, 0, 0, 1}, {128, 0, 0, 2}, {128, 0, 0, 3}}, true);
        fixture.ExhaustDramBundles(11, 7);

        Ptr<QueueDiscItem> item = fixture.CreateItem(300);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::DROP,
                              "Admission should drop when the current open bundle cannot fit the packet and no spare DRAM bundle exists");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::DRAM),
                              "Themis DRAM admission failures should count as DRAM drops");
    }
};

class ThemisAdmissionKeepsUsingOpenBundleWithoutFreeBundleTestCase : public TestCase
{
  public:
    ThemisAdmissionKeepsUsingOpenBundleWithoutFreeBundleTestCase()
        : TestCase("Themis admission still enqueues to DRAM when the current open bundle can fit the packet")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        fixture.CreateBundle(20, {{128, 0, 0, 1}}, true);
        fixture.ExhaustDramBundles(21, 7);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
                              "Admission should reuse the current open bundle even when there is no spare DRAM bundle");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful Themis DRAM admission should not set a drop class");
    }
};

class ThemisAdmissionAllowsNewBundleWhenOpenBundleCannotFitButFreeBundleExistsTestCase
    : public TestCase
{
  public:
    ThemisAdmissionAllowsNewBundleWhenOpenBundleCannotFitButFreeBundleExistsTestCase()
        : TestCase("Themis admission allows DRAM enqueue when the open bundle cannot fit but a free DRAM bundle exists")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        fixture.CreateBundle(30, {{128, 0, 0, 1}, {128, 0, 0, 2}, {128, 0, 0, 3}}, true);

        Ptr<QueueDiscItem> item = fixture.CreateItem(300);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::ENQUEUE_DRAM,
                              "Admission should allow a new DRAM bundle when the open bundle cannot fit and spare bundles remain");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful Themis DRAM admission should not set a drop class");
    }
};

class ThemisTmAqmDropStatsTestCase : public TestCase
{
  public:
    ThemisTmAqmDropStatsTestCase()
        : TestCase("TrafficManager tracks AQM drops separately from SRAM and DRAM drops")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        Ptr<QueueDiscItem> item = fixture.CreateItem(128);

        tm->PacketAdmissionChecked(
            item,
            {AdmissionControl::AdmissionCheckResult::DROP, AdmissionControl::DropClass::AQM});

        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedPackets(),
                              1u,
                              "AQM drops should update the total TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedBytes(),
                              128u,
                              "AQM drops should update the total TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalAqmDroppedPackets(),
                              1u,
                              "AQM drops should update the AQM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalAqmDroppedBytes(),
                              128u,
                              "AQM drops should update the AQM TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramDroppedPackets(),
                              0u,
                              "AQM drops should not affect the SRAM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDramDroppedPackets(),
                              0u,
                              "AQM drops should not affect the DRAM TM drop packet count");
    }
};

class ThemisTmSramDropStatsTestCase : public TestCase
{
  public:
    ThemisTmSramDropStatsTestCase()
        : TestCase("TrafficManager tracks Themis incoming SRAM drops separately from DRAM and AQM")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        fixture.GetTrafficManager()->GetOnChipBuffer()->SetNTotalOnChipBuffer(1);

        Ptr<QueueDiscItem> resident = fixture.CreateSramItem(128, 0, 0, 1);
        fixture.BufferResidentSramItem(resident);

        Ptr<QueueDiscItem> incoming = fixture.CreateSramItem(128, 0, 0, 10);
        tm->PacketAdmissionChecked(
            incoming,
            {AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM, AdmissionControl::DropClass::NONE});

        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedPackets(),
                              1u,
                              "Rejected Themis SRAM admissions should update the total TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedBytes(),
                              128u,
                              "Rejected Themis SRAM admissions should update the total TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramDroppedPackets(),
                              1u,
                              "Rejected Themis SRAM admissions should update the SRAM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramDroppedBytes(),
                              128u,
                              "Rejected Themis SRAM admissions should update the SRAM TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDramDroppedPackets(),
                              0u,
                              "Rejected Themis SRAM admissions should not affect the DRAM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalAqmDroppedPackets(),
                              0u,
                              "Rejected Themis SRAM admissions should not affect the AQM TM drop packet count");
    }
};

class ThemisTmDramDropStatsTestCase : public TestCase
{
  public:
    ThemisTmDramDropStatsTestCase()
        : TestCase("TrafficManager tracks buffered DRAM drops separately from SRAM and AQM")
    {
    }

  private:
    void DoRun() override
    {
        ThemisControlFixture fixture;
        Ptr<TrafficManager> tm = fixture.GetTrafficManager();
        BundleData dramBundle = fixture.CreateBundle(40, {{128, 0, 0, 5}}, false);
        fixture.BufferDramBundleInVoqs(dramBundle);

        tm->DropThemisBufferedDramItem(dramBundle.items.front(), dramBundle.bundle, true);

        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedPackets(),
                              1u,
                              "Buffered DRAM drops should update the total TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDroppedBytes(),
                              128u,
                              "Buffered DRAM drops should update the total TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDramDroppedPackets(),
                              1u,
                              "Buffered DRAM drops should update the DRAM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalDramDroppedBytes(),
                              128u,
                              "Buffered DRAM drops should update the DRAM TM drop byte count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalSramDroppedPackets(),
                              0u,
                              "Buffered DRAM drops should not affect the SRAM TM drop packet count");
        NS_TEST_ASSERT_MSG_EQ(tm->GetNTotalAqmDroppedPackets(),
                              0u,
                              "Buffered DRAM drops should not affect the AQM TM drop packet count");
    }
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * rief Themis Control Test Suite
 */
static class ThemisControlTestSuite : public TestSuite
{
  public:
    ThemisControlTestSuite()
        : TestSuite("themis-control", UNIT)
    {
        AddTestCase(new ThemisLegacyVariantIsDefaultTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisVariantNameConfigurationTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisVariantNameRejectionTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisPortwiseThresholdAggregatesTrafficClassesTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisPortwiseSwapOutSelectsTriggeredPortTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisPortwiseSwapInSelectsLocalMinimumRankTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisPortwiseOpenBundleIsPerPortTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisHeadReadbackSealsOpenBundleTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisHeadReadbackDeduplicatesInflightBundleTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisSchedulerBlocksOnHeadReadbackTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisBlockedPortIgnoresCreditTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisHeadReadbackCompletionUnblocksPortTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisSwapInInflightHeadRequestUnblocksPortTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisSwapInPrefersClosedBundleTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisSwapInFallsBackToOpenBundleTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisHeadReadbackProtectsHeadFromOverflowTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisLowWatermarkReadbackDoesNotProtectHeadTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisPendingHeadSurvivesLaterReadbackAndSwapOutTestCase(),
                    TestCase::QUICK);
        AddTestCase(new ThemisRepeatedHeadReadbackCountsOneDramObservationTestCase(),
                    TestCase::QUICK);
        AddTestCase(new ThemisSramHitRateUsesTotalSramDequeuesTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisUniqueSramDequeueCountsUidOnceTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisDramMissThenSramHitCountsBothTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisLowWatermarkReadbackCountsAsSramDequeueTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisHeadReadbackDropKeepsDramCreditCountTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisUniqueDequeueCountsIgnoreFailedAttemptsAndTrackDistinctUidsTestCase(),
                    TestCase::QUICK);
        AddTestCase(new ThemisAdmissionDropsWhenOpenBundleCannotFitAndNoFreeBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(new ThemisAdmissionKeepsUsingOpenBundleWithoutFreeBundleTestCase(),
                    TestCase::QUICK);
        AddTestCase(
            new ThemisAdmissionAllowsNewBundleWhenOpenBundleCannotFitButFreeBundleExistsTestCase(),
            TestCase::QUICK);
        AddTestCase(new ThemisTmAqmDropStatsTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisTmSramDropStatsTestCase(), TestCase::QUICK);
        AddTestCase(new ThemisTmDramDropStatsTestCase(), TestCase::QUICK);
    }
} g_themisControlTestSuite; ///< the test suite
