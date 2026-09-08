/*
 * Copyright (c) 2022 Xi'an Jiaotong University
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
 *
 * Authors: Shunlei Yang <yxlzqmysl0405@stu.xjtu.edu.cn>
 */

#include "traffic-manager-helper.h"

#include "ns3/DT-admission-control.h"
#include "ns3/DT-eviction-control.h"
#include "ns3/abort.h"
#include "ns3/bandwidth-aware-eviction-control.h"
#include "ns3/data-rate.h"
#include "ns3/hybrid-virtual-output-queue.h"
#include "ns3/log.h"
#include "ns3/string.h"
#include "ns3/themis-admission-control.h"
#include "ns3/themis-eviction-control.h"
#include "ns3/themis-virtual-output-queue.h"
#include "ns3/unified-virtual-output-queue.h"

#include <cstdint>
#include <vector>

namespace ns3
{

namespace
{

// Base eviction thresholds are the bytes transmitted by the egress link in these windows.
constexpr uint64_t BASE_EVICT_LOW_WINDOW_NS = 10'000;  // 10 us
constexpr uint64_t BASE_EVICT_HIGH_WINDOW_NS = 20'000; // 20 us
constexpr uint64_t BITS_PER_BYTE = 8;
constexpr uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;
constexpr uint64_t BITS_PER_BYTE_SECOND = BITS_PER_BYTE * NANOSECONDS_PER_SECOND;

uint64_t
BytesTransmittedInWindow(const DataRate& rate, uint64_t windowNs)
{
    // Evaluate rate * window / 8 using integer arithmetic.  Splitting the rate avoids
    // overflowing the intermediate product for large but valid uint64_t bit rates.
    const uint64_t bitsPerSecond = rate.GetBitRate();
    const uint64_t wholeBytesPerNanosecond = bitsPerSecond / BITS_PER_BYTE_SECOND;
    const uint64_t remainingBitsPerSecond = bitsPerSecond % BITS_PER_BYTE_SECOND;
    return wholeBytesPerNanosecond * windowNs +
           (remainingBitsPerSecond * windowNs) / BITS_PER_BYTE_SECOND;
}

} // namespace

NS_LOG_COMPONENT_DEFINE("TrafficManagerHelper");

TrafficManagerHelper::TrafficManagerHelper(TrafficManagerConfig tmConfig)
    : m_tmConfig(tmConfig)
{
    NS_LOG_FUNCTION(this);
    Setup();
}

void
TrafficManagerHelper::Setup()
{
    NS_LOG_FUNCTION(this);
    m_tmConfig.Print(std::cout);
    m_tmConfig.CheckValid();
    // traffic manager
    m_trafficManagerFactory.SetTypeId("ns3::TrafficManager");
    m_trafficManagerFactory.Set("PortNum", UintegerValue(m_tmConfig.nPort));
    m_trafficManagerFactory.Set("TrafficClassNum", UintegerValue(m_tmConfig.nTrafficClass));
    // off chip buffer
    m_offChipBufferFactory.SetTypeId("ns3::OffChipBuffer");
    m_offChipBufferFactory.Set("WCacheChunckSize", UintegerValue(m_tmConfig.wcacheChunckSize));
    m_offChipBufferFactory.Set("WCacheChunckNum", UintegerValue(m_tmConfig.wcacheChunckNum));
    m_offChipBufferFactory.Set("DramBufferSize", UintegerValue(m_tmConfig.dramBufferSize));
    m_offChipBufferFactory.Set("DramBufferNum", UintegerValue(m_tmConfig.dramBufferNum));

    m_dramSchedulerFactory.SetTypeId("ns3::DramRequestScheduler");

    m_memorySystemFactory.SetTypeId("ns3::MemorySystem");
    m_memorySystemFactory.Set("DramAtomicOpsize", UintegerValue(m_tmConfig.dramAtomicOpsize));
    m_memorySystemFactory.Set("DramConfigPath", StringValue(m_tmConfig.dramConfigPath));
    m_memorySystemFactory.Set("DramChannelNum", UintegerValue(m_tmConfig.dramChannelNum));
    m_memorySystemFactory.Set("ClockPeriod", TimeValue(m_tmConfig.dramClockPeriod));

    m_dramTxnQueueInfcFatory.SetTypeId("ns3::TxnQueueInterface");
    m_dramTxnQueueInfcFatory.Set("TxnQueueNum", UintegerValue(m_tmConfig.dramChannelNum));
    // on chip buffer
    m_onChipBufferFactory.SetTypeId("ns3::OnChipBuffer");
    m_onChipBufferFactory.Set("SramBufferSize", UintegerValue(m_tmConfig.sramBufferSize));
    m_onChipBufferFactory.Set("SramBufferNum", UintegerValue(m_tmConfig.sramBufferNum));

    // voq
    m_voqManagerFactory.SetTypeId("ns3::VirtualOutputQueueManager");
    m_voqManagerFactory.Set("VOQNum", UintegerValue(m_tmConfig.nPort * m_tmConfig.nTrafficClass));
    // prefetch
    m_oqManagerFactory.SetTypeId("ns3::OutputQueueManager");
    m_oqManagerFactory.Set("CreditSize", UintegerValue(m_tmConfig.dramBufferSize));
    // bm
    switch (m_tmConfig.bmPolicy)
    {
    case (TrafficManagerConfig::BufferManagerPolicy::DT): {
        m_admissionControlFactory.SetTypeId("ns3::DTAdmissionControl");
        m_evictionControlFactory.SetTypeId("ns3::DTEvictionControl");
        break;
    }
    case (TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE): {
        m_admissionControlFactory.SetTypeId("ns3::BandwidthAwareAdmissionControl");
        m_evictionControlFactory.SetTypeId("ns3::BandwidthAwareEvictionControl");
        break;
    }
    case (TrafficManagerConfig::BufferManagerPolicy::OCCAMY): {
        m_admissionControlFactory.SetTypeId("ns3::OccamyAdmissionControl");
        m_evictionControlFactory.SetTypeId("ns3::OccamyEvictionControl");
        break;
    }
    case (TrafficManagerConfig::BufferManagerPolicy::PUSHOUT): {
        m_admissionControlFactory.SetTypeId("ns3::PushoutAdmissionControl");
        m_evictionControlFactory.SetTypeId("ns3::PushoutEvictionControl");
        break;
    }
    case (TrafficManagerConfig::BufferManagerPolicy::THEMIS): {
        m_admissionControlFactory.SetTypeId("ns3::ThemisAdmissionControl");
        m_evictionControlFactory.SetTypeId("ns3::ThemisEvictionControl");
        break;
    }
    default: {
        // do nothing
        NS_ASSERT_MSG(false, "SwitchMmuHelper: unknown admission policy");
    }
    }
}

TrafficManagerHelper::~TrafficManagerHelper()
{
    NS_LOG_FUNCTION(this);
}

Ptr<TrafficManager>
TrafficManagerHelper::Install(Ptr<Node> node)
{
    if (node->GetObject<TrafficManager>())
    {
        NS_FATAL_ERROR("TrafficManagerHelper::Install: Aggregating "
                       "traffic manager to a node with an existing TrafficManager object");
    }

    std::cout << "router node id: " << node->GetId() << std::endl;

    std::cout << "create tm" << std::endl;
    // create tm
    Ptr<TrafficManager> tm = m_trafficManagerFactory.Create<TrafficManager>();
    NS_ASSERT_MSG(tm, "TrafficManagerHelper::Install: create traffic manager failed");
    tm->SetConfig(m_tmConfig);

    Ptr<OffChipBuffer> offChipBuffer;
    if (m_tmConfig.UsesOffChipBuffer())
    {
        // create off chip buffer
        std::cout << "create off chip buffer" << std::endl;
        offChipBuffer = m_offChipBufferFactory.Create<OffChipBuffer>();
        Ptr<MemorySystem> memorySystem = m_memorySystemFactory.Create<MemorySystem>();
        Ptr<DramRequestScheduler> dramScheduler =
            m_dramSchedulerFactory.Create<DramRequestScheduler>();
        Ptr<TxnQueueInterface> txnQueueInfc = m_dramTxnQueueInfcFatory.Create<TxnQueueInterface>();

        NS_ASSERT_MSG(offChipBuffer,
                      "TrafficManagerHelper::Install: create off chip buffer failed");
        NS_ASSERT_MSG(memorySystem, "TrafficManagerHelper::Install: create memory system failed");
        NS_ASSERT_MSG(dramScheduler, "TrafficManagerHelper::Install: create dram scheduler failed");
        NS_ASSERT_MSG(txnQueueInfc,
                      "TrafficManagerHelper::Install: create dram txn queue interface failed");

        uint32_t wcacheChunckSize = offChipBuffer->GetWcacheChunckSize();
        uint32_t dramAtomicOpsize = memorySystem->GetDramAtomicOpsize();
        memorySystem->SetDramBatchSize(wcacheChunckSize / dramAtomicOpsize);
        memorySystem->SetTxnQueueInterface(txnQueueInfc);

        offChipBuffer->SetMemorySystem(memorySystem);
        offChipBuffer->SetDramScheduler(dramScheduler);

        tm->SetOffChipBuffer(offChipBuffer);
    }

    std::cout << "create on chip buffer" << std::endl;
    // create on chip buffer
    Ptr<OnChipBuffer> onChipBuffer = m_onChipBufferFactory.Create<OnChipBuffer>();
    NS_ASSERT_MSG(onChipBuffer, "TrafficManagerHelper::Install: create on chip buffer failed");

    tm->SetOnChipBuffer(onChipBuffer);

    std::cout << "create admission control" << std::endl;
    // create admission control
    Ptr<AdmissionControl> admissionControl = m_admissionControlFactory.Create<AdmissionControl>();
    NS_ASSERT_MSG(admissionControl,
                  "TrafficManagerHelper::Install: create admission control failed");

    tm->SetAdmissionControl(admissionControl);

    std::cout << "create eviction control" << std::endl;
    // create eviction control
    Ptr<EvictionControl> evictionControl = m_evictionControlFactory.Create<EvictionControl>();
    NS_ASSERT_MSG(evictionControl, "TrafficManagerHelper::Install: create eviction control failed");
    tm->SetEvictionControl(evictionControl);

    std::cout << "create voq manager" << std::endl;
    // create voq manager
    Ptr<VirtualOutputQueueManager> voqManager =
        m_voqManagerFactory.Create<VirtualOutputQueueManager>();
    NS_ASSERT_MSG(voqManager, "TrafficManagerHelper::Install: create voq manager failed");

    std::cout << "voqs: " << voqManager->GetNVOQ() << std::endl;
    std::vector<bool> evictThresholdsChecked(tm->GetNPort(), false);
    std::vector<uint64_t> evictLowThresholds(tm->GetNPort());
    std::vector<uint64_t> evictHighThresholds(tm->GetNPort());
    for (uint32_t i = 0; i < voqManager->GetNVOQ(); i++)
    {
        // only support one queue per priority now
        Ptr<VirtualOutputQueue> queue;
        if (m_tmConfig.bmPolicy == TrafficManagerConfig::BufferManagerPolicy::THEMIS)
        {
            queue = CreateObject<ThemisVirtualOutputQueue>();
        }
        else if (m_tmConfig.bufferModel == TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM)
        {
            queue = CreateObject<HybridVirtualOutputQueue>();
        }
        else if ((m_tmConfig.bufferModel == TrafficManagerConfig::BufferModel::SRAM_ONLY) ||
                 (m_tmConfig.bufferModel == TrafficManagerConfig::BufferModel::DRAM_DIRECT))
        {
            queue = CreateObject<UnifiedVirtualOutputQueue>();
        }
        else
        {
            NS_ASSERT_MSG(false, "TrafficManagerHelper::Install: unknown type");
        }

        NS_ASSERT_MSG(queue, "TrafficManagerHelper::Install: create voq failed");
        queue->SetId(i);
        voqManager->AddInternalQueue(queue);

        const uint32_t port = tm->MapVOQPort(i);
        NS_ABORT_MSG_IF(port >= tm->GetNPort(),
                        "TrafficManagerHelper::Install: VOQ maps to an invalid port " << port);
        if (!evictThresholdsChecked[port])
        {
            evictThresholdsChecked[port] = true;
            NS_ABORT_MSG_IF(port >= node->GetNDevices(),
                            "TrafficManagerHelper::Install: VOQ port " << port
                                                                       << " has no NetDevice");
            Ptr<NetDevice> device = node->GetDevice(port);
            NS_ABORT_MSG_IF(!device,
                            "TrafficManagerHelper::Install: VOQ port " << port
                                                                       << " has a null NetDevice");

            DataRateValue rateValue;
            NS_ABORT_MSG_UNLESS(device->GetAttributeFailSafe("DataRate", rateValue),
                                "TrafficManagerHelper::Install: egress device for port "
                                    << port << " has no DataRate attribute");
            const DataRate egressRate = rateValue.Get();
            NS_ABORT_MSG_IF(egressRate.GetBitRate() == 0,
                            "TrafficManagerHelper::Install: egress DataRate for port "
                                << port << " must be positive");

            const uint64_t lowThreshold =
                BytesTransmittedInWindow(egressRate, BASE_EVICT_LOW_WINDOW_NS);
            const uint64_t highThreshold =
                BytesTransmittedInWindow(egressRate, BASE_EVICT_HIGH_WINDOW_NS);
            NS_ABORT_MSG_IF(lowThreshold == 0 || highThreshold <= lowThreshold,
                            "TrafficManagerHelper::Install: invalid eviction thresholds for port "
                                << port << ": low=" << lowThreshold << ", high=" << highThreshold);
            evictLowThresholds[port] = lowThreshold;
            evictHighThresholds[port] = highThreshold;
        }

        queue->SetEvictHighTh(evictHighThresholds[port]);
        queue->SetEvictLowTh(evictLowThresholds[port]);
    }

    std::cout << "config sram only queue" << std::endl;
    for (auto id : m_tmConfig.m_protectedMap)
    {
        uint32_t port = id.first;
        uint32_t tc = id.second;
        uint32_t voqId = tm->MapVOQId(port, tc);

        Ptr<VirtualOutputQueue> voq = voqManager->GetInternalQueue(voqId);
        NS_ASSERT_MSG(voq, "TrafficManagerHelper::Install: can not get voq");
        voq->SetSramOnlyFlag(true);
        std::cout << "set voq protected: " << port << ", " << tc << ", " << voqId << std::endl;
    }

    tm->SetVOQManager(voqManager);

    // create credit scheudler
    for (uint32_t port = 0; port < tm->GetNPort(); port++)
    {
        std::cout << "create credit scheduler for port: " << port << std::endl;
        Ptr<LeafNode> root = CreateObject<LeafNode>();
        NS_ASSERT_MSG(root, "TrafficManagerHelper::Install: create scheduler failed");
        root->SetPolicy(ScheduleNode::Policy::SP);
        for (uint32_t tc = 0; tc < tm->GetNTrafficClass(); tc++)
        {
            uint32_t id = tm->MapVOQId(port, tc);
            std::cout << "credit scheduler connect voq: " << id << std::endl;
            Ptr<VirtualOutputQueue> queue = voqManager->GetInternalQueue(id);
            NS_ASSERT_MSG(queue, "TrafficManagerHelper::Install: can not get voq");
            root->AddChild(queue);
        }
        tm->AddCreditScheduler(root);
    }

    std::cout << "create evict scheduler" << std::endl;
    // create evict scheduler
    Ptr<InternalNode> root = CreateObject<InternalNode>();
    NS_ASSERT_MSG(root, "TrafficManagerHelper::Install: create root evict scheduler failed");
    root->SetPolicy(ScheduleNode::Policy::SP);
    for (uint32_t tc = 0; tc < tm->GetNTrafficClass(); tc++)
    {
        Ptr<LeafNode> leaf = CreateObject<LeafNode>();
        NS_ASSERT_MSG(leaf, "TrafficManagerHelper::Install: create leaf evict scheduler failed");
        leaf->SetPolicy(ScheduleNode::Policy::RR);
        for (uint32_t port = 0; port < tm->GetNPort(); port++)
        {
            uint32_t id = tm->MapVOQId(port, tc);
            std::cout << "evict scheduler connect voq: " << id << std::endl;
            Ptr<VirtualOutputQueue> queue = voqManager->GetInternalQueue(id);
            NS_ASSERT_MSG(queue, "TrafficManagerHelper::Install: can not get voq");
            leaf->AddChild(queue);
        }
        root->AddChild(leaf);
    }
    tm->SetEvictScheduler(root);

    if (offChipBuffer)
    {
        tm->AggregateObject(offChipBuffer);
    }
    tm->AggregateObject(onChipBuffer);
    tm->AggregateObject(admissionControl);
    tm->AggregateObject(evictionControl);
    tm->AggregateObject(voqManager);

    for (uint32_t port = 0; port < tm->GetNPort(); port++)
    {
        Ptr<NetDevice> dev = node->GetDevice(port);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        Ptr<QueueDisc> qd = tc->GetRootQueueDiscOnDevice(dev);
        const uint64_t egressBufferSize = m_tmConfig.GetEgressBufferSize(port);
        const QueueSize queueSize(QueueSizeUnit::BYTES, egressBufferSize);

        NS_ABORT_MSG_UNLESS(qd->SetMaxSize(queueSize),
                            "TrafficManagerHelper::Install: failed to set root queue size for port "
                                << port);
        for (std::size_t index = 0; index < qd->GetNQueueDiscClasses(); ++index)
        {
            Ptr<QueueDisc> child = qd->GetQueueDiscClass(index)->GetQueueDisc();
            NS_ABORT_MSG_UNLESS(
                child->SetMaxSize(queueSize),
                "TrafficManagerHelper::Install: failed to set child queue size for port " << port);
        }

        m_oqManagerFactory.Set("Port", UintegerValue(port));
        m_oqManagerFactory.Set("EgressBufferSize", UintegerValue(egressBufferSize));
        Ptr<OutputQueueManager> oqManager = m_oqManagerFactory.Create<OutputQueueManager>();
        NS_ASSERT_MSG(oqManager, "TrafficManagerHelper::Install: create oq manager failed");

        oqManager->SetRootQueueDisc(qd);
        tm->AddOQManager(oqManager);
    }

    node->AggregateObject(tm);

    return tm;
}

void
TrafficManagerHelper::Install(NodeContainer c)
{
    for (NodeContainer::Iterator i = c.Begin(); i != c.End(); ++i)
    {
        Install(*i);
    }
}

} // namespace ns3
