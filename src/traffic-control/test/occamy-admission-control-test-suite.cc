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
#include "ns3/occamy-admission-control.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/on-chip-buffer.h"
#include "ns3/packet.h"
#include "ns3/queue-item.h"
#include "ns3/test.h"
#include "ns3/traffic-manager.h"
#include "ns3/traffic-manager-config.h"
#include "ns3/unified-virtual-output-queue.h"
#include "ns3/virtual-output-queue-manager.h"

using namespace ns3;

namespace
{

class OccamyAdmissionControlTestItem : public QueueDiscItem
{
  public:
    explicit OccamyAdmissionControlTestItem(Ptr<Packet> packet)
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

class OccamyAdmissionControlFixture
{
  public:
    explicit OccamyAdmissionControlFixture(TrafficManagerConfig::AdmissionPolicy policy)
    {
        TrafficManagerConfig config;
        config.nPort = 2;
        config.nTrafficClass = 1;
        config.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        config.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        config.admissionPolicy = policy;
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
        m_tm->SetPriorityDTDropAlpha(0, 2.0);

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
            Ptr<UnifiedVirtualOutputQueue> voq = CreateObject<UnifiedVirtualOutputQueue>();
            voq->SetId(i);
            m_voqManager->AddInternalQueue(voq);
        }
        m_voqManager->Initialize();
        m_tm->SetVOQManager(m_voqManager);

        m_admission = CreateObject<OccamyAdmissionControl>();
        m_tm->SetAdmissionControl(m_admission);

        m_tm->AggregateObject(m_onChipBuffer);
        m_tm->AggregateObject(m_offChipBuffer);
        m_tm->AggregateObject(m_voqManager);
        m_tm->AggregateObject(m_admission);
    }

    Ptr<QueueDiscItem> CreateItem(uint32_t size, uint32_t port = 0, uint32_t tc = 0) const
    {
        Ptr<Packet> packet = Create<Packet>(size);
        packet->SetTmDstPort(port);
        packet->SetTmTrafficClass(tc);
        return Create<OccamyAdmissionControlTestItem>(packet);
    }

    void PreloadSram(uint32_t size, uint32_t sramBufferOccupy, uint32_t port = 0, uint32_t tc = 0)
    {
        Ptr<QueueDiscItem> item = CreateItem(size, port, tc);
        item->GetPacket()->SetSramBufferOccupy(sramBufferOccupy);
        m_onChipBuffer->Write(item);
        m_voqManager->Enqueue(item, m_tm->MapVOQId(port, tc));
    }

    Ptr<OccamyAdmissionControl> GetAdmission() const
    {
        return m_admission;
    }

    Ptr<VirtualOutputQueueManager> GetVOQManager() const
    {
        return m_voqManager;
    }

  private:
    Ptr<TrafficManager> m_tm;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<OffChipBuffer> m_offChipBuffer;
    Ptr<VirtualOutputQueueManager> m_voqManager;
    Ptr<OccamyAdmissionControl> m_admission;
};

class OccamyAdmissionControlSramTestCase : public TestCase
{
  public:
    OccamyAdmissionControlSramTestCase()
        : TestCase("Occamy admission uses the DT threshold to enqueue into SRAM")
    {
    }

  private:
    void DoRun() override
    {
        OccamyAdmissionControlFixture fixture(TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY);
        Ptr<QueueDiscItem> item = fixture.CreateItem(128);

        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::ENQUEUE_SRAM,
                              "OCCAMY should admit packets into SRAM when the DT threshold passes");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::NONE),
                              "Successful OCCAMY SRAM admission should not set a drop class");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetSramBufferOccupy(),
                              1u,
                              "OCCAMY should reserve exactly one SRAM buffer for a 128-byte packet");
    }
};

class OccamyAdmissionControlHybridDropTestCase : public TestCase
{
  public:
    OccamyAdmissionControlHybridDropTestCase()
        : TestCase("Occamy admission never spills directly to DRAM under HYBRID admission")
    {
    }

  private:
    void DoRun() override
    {
        OccamyAdmissionControlFixture fixture(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.PreloadSram(19 * 256, 19);

        Ptr<QueueDiscItem> item = fixture.CreateItem(256);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::DROP,
                              "OCCAMY should drop when the DT threshold fails instead of spilling to DRAM");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::SRAM),
                              "OCCAMY threshold failures should count as SRAM drops");
        NS_TEST_ASSERT_MSG_EQ(item->GetPacket()->GetWcacheChunckOccupy(),
                              0u,
                              "OCCAMY should not allocate any off-chip write-cache chunks on admission");
    }
};

class OccamyAdmissionControlAqmDropTestCase : public TestCase
{
  public:
    OccamyAdmissionControlAqmDropTestCase()
        : TestCase("Occamy admission preserves the DT max-queue-size drop behavior")
    {
    }

  private:
    void DoRun() override
    {
        OccamyAdmissionControlFixture fixture(TrafficManagerConfig::AdmissionPolicy::HYBRID);
        fixture.GetVOQManager()->SetMaxQueueSize(0, 100);

        Ptr<QueueDiscItem> item = fixture.CreateItem(128);
        auto result = fixture.GetAdmission()->CheckAdmission(item);

        NS_TEST_ASSERT_MSG_EQ(result.result,
                              AdmissionControl::AdmissionCheckResult::DROP,
                              "OCCAMY should still drop packets that exceed the VOQ max queue size");
        NS_TEST_ASSERT_MSG_EQ(static_cast<int>(result.dropClass),
                              static_cast<int>(AdmissionControl::DropClass::AQM),
                              "VOQ max queue size failures should count as AQM drops");
    }
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * \brief Occamy Admission Control Test Suite
 */
static class OccamyAdmissionControlTestSuite : public TestSuite
{
  public:
    OccamyAdmissionControlTestSuite()
        : TestSuite("occamy-admission-control", UNIT)
    {
        AddTestCase(new OccamyAdmissionControlSramTestCase(), TestCase::QUICK);
        AddTestCase(new OccamyAdmissionControlHybridDropTestCase(), TestCase::QUICK);
        AddTestCase(new OccamyAdmissionControlAqmDropTestCase(), TestCase::QUICK);
    }
} g_occamyAdmissionControlTestSuite; ///< the test suite
