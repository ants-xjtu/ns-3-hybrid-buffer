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

#include "switch-mmu-helper.h"

#include "ns3/log.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("SwitchMmuHelper");

SwitchMmuHelper::SwitchMmuHelper(const std::string& config_path)
    : m_configPath(config_path)
{
    NS_LOG_FUNCTION(this);
    m_mmuFactory.SetTypeId("ns3::SwitchMmu");
    m_offChipBufferFactory.SetTypeId("ns3::OffChipBuffer");
    m_onChipBufferFactory.SetTypeId("ns3::OnChipBuffer");
    m_sramBufferPoolFactory.SetTypeId("ns3::SramBufferPool");
    m_writeBufferPoolFactory.SetTypeId("ns3::SramBufferPool");
    m_dramBufferPoolFactory.SetTypeId("ns3::DramBufferPool");
    m_voqManagerFactory.SetTypeId("ns3::VirtualOutputQueueManager");
    m_oqManagerFactory.SetTypeId("ns3::OutputQueueManager");
    m_admissionControlFactory.SetTypeId("ns3::DTAdmissionControl");
    m_evictionControlFactory.SetTypeId("ns3::DTEvictionControl");
    m_memorySystemFactory.SetTypeId("ns3::MemorySystem");
}

SwitchMmuHelper::~SwitchMmuHelper()
{
    NS_LOG_FUNCTION(this);
}

Ptr<SwitchMmu>
SwitchMmuHelper::Install(Ptr<Node> node)
{
    if (node->GetObject<SwitchMmu>())
    {
        NS_FATAL_ERROR("SwitchMmuHelper:Install (): Aggregating "
                       "an switch mmu to a node with an existing SwitchMmu object");
    }
    
    Ptr<SwitchMmu> mmu = m_mmuFactory.Create<SwitchMmu>();
    Ptr<OffChipBuffer> offChipBuffer = m_offChipBufferFactory.Create<OffChipBuffer>();
    Ptr<OffChipBuffer> onChipBuffer = m_onChipBufferFactory.Create<OnChipBuffer>();
    Ptr<AdmissionControl> admissionControl = m_admissionControlFactory.Create<DTAdmissionControl>();
    Ptr<EvictionControl> evictionControl = m_evictionControlFactory.Create<DTEvictionControl>();
    Ptr<VirtualOutputQueueManager> voqManager = m_voqManagerFactory.Create<VirtualOutputQueueManager>();
    
    mmu->AggregateObject(offChipBuffer);
    mmu->AggregateObject(onChipBuffer);
    mmu->AggregateObject(admissionControl);
    mmu->AggregateObject(evictionControl);
    mmu->AggregateObject(voqManager);

    for (uint32_t port; port < node->GetNDevices(); port++) {
        Ptr<NetDevice> dev = node->GetDevice(port);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        Ptr<QueueDisc> qd = tc->GetRootQueueDiscOnDevice(dev);
        m_oqManagerFactory.Set("Port", UintegerValue(port));
        Ptr<OutputQueueManager> oqManager = m_oqManagerFactory.Create<OutputQueueManager>();
        oqManager->SetRootQueueDisc(qd);
        mmu->AddOQManager(oqManager);
    }

    node->AggregateObject(mmu);

    return mmu;
}

void
SwitchMmuHelper::Install(NodeContainer c)
{
    for (NodeContainer::Iterator i = c.Begin(); i != c.End(); ++i)
    {
        Install(*i);
    }
}
} // namespace ns3
