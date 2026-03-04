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
#include "ns3/sram-buffer-pool.h"
#include "ns3/dram-buffer-pool.h"
#include "ns3/string.h"

#include "ns3/log.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("TrafficManagerHelper");

TrafficManagerHelper::TrafficManagerHelper(TrafficManager::RouterConfig routerConfig)
    : m_routerConfig(routerConfig)
{
    NS_LOG_FUNCTION(this);
    Setup();
}

void
TrafficManagerHelper::Setup()
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.Print(std::cout);
    // mmu
    m_mmuFactory.SetTypeId("ns3::SwitchMmu");
    m_mmuFactory.Set("PortNum", UintegerValue(m_routerConfig.nPort));
    m_mmuFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
    // off chip buffer
    m_offChipBufferFactory.SetTypeId("ns3::OffChipBuffer");

    m_writeBufferPoolFactory.SetTypeId("ns3::SramBufferPool");
    m_writeBufferPoolFactory.Set("BufferSize", UintegerValue(m_routerConfig.writeBufferSize));
    m_writeBufferPoolFactory.Set("TotalBufferNum", UintegerValue(m_routerConfig.writeBufferNum));
    
    m_dramBufferPoolFactory.SetTypeId("ns3::DramBufferPool");
    m_dramBufferPoolFactory.Set("BufferSize", UintegerValue(m_routerConfig.dramBufferSize));
    m_dramBufferPoolFactory.Set("TotalBufferNum", UintegerValue(m_routerConfig.dramBufferNum));

    m_memorySystemFactory.SetTypeId("ns3::MemorySystem");
    m_memorySystemFactory.Set("DramAtomicOpsize", UintegerValue(m_routerConfig.dramAtomicOpsize));
    m_memorySystemFactory.Set("DramConfigPath", StringValue(m_routerConfig.dramConfigPath));
    m_memorySystemFactory.Set("DramBatchSize", UintegerValue(MemorySystem::DEFAULT_BATCH_SIZE));
    m_memorySystemFactory.Set("DramChannelNum", UintegerValue(MemorySystem::DEFAULT_CHANNEL_NUM));
    // on chip buffer
    m_onChipBufferFactory.SetTypeId("ns3::OnChipBuffer");

    m_sramBufferPoolFactory.SetTypeId("ns3::SramBufferPool");
    m_sramBufferPoolFactory.Set("BufferSize", UintegerValue(m_routerConfig.sramBufferSize));
    m_sramBufferPoolFactory.Set("TotalBufferNum", UintegerValue(m_routerConfig.sramBufferNum));
    // voq
    m_voqManagerFactory.SetTypeId("ns3::VirtualOutputQueueManager");
    m_voqManagerFactory.Set("PortNum", UintegerValue(m_routerConfig.nPort));
    m_voqManagerFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
    m_voqManagerFactory.Set("QueueType", EnumValue(m_routerConfig.queueType));
    // prefetch
    m_oqManagerFactory.SetTypeId("ns3::OutputQueueManager");
    // bm
    switch (m_routerConfig.bmPolicy) {
        case (TrafficManager::BMPolicy::DT): {
            m_admissionControlFactory.SetTypeId("ns3::DTAdmissionControl");
            m_admissionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
            
            m_evictionControlFactory.SetTypeId("ns3::DTEvictionControl");
            m_evictionControlFactory.Set("PortNum", UintegerValue(m_routerConfig.nPort));
            m_evictionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
            break;
        }
        case (TrafficManager::BMPolicy::BANDWIDTH_AWARE): {
            m_admissionControlFactory.SetTypeId("ns3::BandwidthAwareAdmissionControl");
            m_admissionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
            
            m_evictionControlFactory.SetTypeId("ns3::BandwidthAwareEvictionControl");
            m_evictionControlFactory.Set("PortNum", UintegerValue(m_routerConfig.nPort));
            m_evictionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
            m_evictionControlFactory.Set("WeightNum", UintegerValue(8));
            break;
        }
        case (TrafficManager::BMPolicy::OCCAMY): {
            m_admissionControlFactory.SetTypeId("ns3::OccamyAdmissionControl");
            m_admissionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
            
            m_evictionControlFactory.SetTypeId("ns3::OccamyEvictionControl");
            m_evictionControlFactory.Set("PortNum", UintegerValue(m_routerConfig.nPort));
            m_evictionControlFactory.Set("PriorityNum", UintegerValue(m_routerConfig.nPriority));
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
    if (node->GetObject<TrafficManager>()) {
        NS_FATAL_ERROR("SwitchMmuHelper:Install (): Aggregating "
                       "an switch mmu to a node with an existing SwitchMmu object");
    }
    
    std::cout << "router node id: " << node->GetId() << std::endl;

    // create mmu
    Ptr<TrafficManager> tm = m_mmuFactory.Create<TrafficManager>();
    
    // create off chip buffer
    Ptr<OffChipBuffer> offChipBuffer = m_offChipBufferFactory.Create<OffChipBuffer>();
    Ptr<BufferPool> dramBufferPool = m_dramBufferPoolFactory.Create<BufferPool>();
    Ptr<BufferPool> writeBufferPool = m_writeBufferPoolFactory.Create<BufferPool>();
    Ptr<MemorySystem> memorySystem = m_memorySystemFactory.Create<MemorySystem>();

    offChipBuffer->SetMemorySystem(memorySystem);
    offChipBuffer->SetOffChipBufferPool(dramBufferPool);
    offChipBuffer->SetWriteBufferPool(writeBufferPool);

    tm->SetOffChipBuffer(offChipBuffer);

    // create on chip buffer
    Ptr<OnChipBuffer> onChipBuffer = m_onChipBufferFactory.Create<OnChipBuffer>();
    Ptr<BufferPool> sramBufferPool = m_sramBufferPoolFactory.Create<BufferPool>();

    onChipBuffer->SetOnChipBufferPool(sramBufferPool);

    tm->SetOnChipBuffer(onChipBuffer);

    // create admission control
    Ptr<AdmissionControl> admissionControl = m_admissionControlFactory.Create<AdmissionControl>();
    tm->SetAdmissionControl(admissionControl);

    // create eviction control
    Ptr<EvictionControl> evictionControl = m_evictionControlFactory.Create<EvictionControl>();
    tm->SetEvictionControl(evictionControl);
    evictionControl->SetProtectedMap(m_routerConfig.m_protectedMap);

    // create voq manager
    Ptr<VirtualOutputQueueManager> voqManager = m_voqManagerFactory.Create<VirtualOutputQueueManager>();
    tm->SetVOQManager(voqManager);

    tm->AggregateObject(offChipBuffer);
    tm->AggregateObject(onChipBuffer);
    tm->AggregateObject(admissionControl);
    tm->AggregateObject(evictionControl);
    tm->AggregateObject(voqManager);

    for (uint32_t port = 0; port < tm->GetNPort(); port++) {
        Ptr<NetDevice> dev = node->GetDevice(port);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        Ptr<QueueDisc> qd = tc->GetRootQueueDiscOnDevice(dev);
        m_oqManagerFactory.Set("Port", UintegerValue(port));
        Ptr<OutputQueueManager> oqManager = m_oqManagerFactory.Create<OutputQueueManager>();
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
