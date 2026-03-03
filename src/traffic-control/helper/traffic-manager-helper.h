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

#ifndef TRAFFIC_MANAGER_HELPER_H
#define TRAFFIC_MANAGER_HELPER_H

#include "ns3/node-container.h"
#include "ns3/node.h"
#include "ns3/object.h"
#include "ns3/traffic-manager.h"
#include "ns3/buffer-pool.h"
#include "ns3/admission-control.h"
#include "ns3/eviction-control.h"
#include "ns3/off-chip-buffer.h"
#include "ns3/object-factory.h"
#include "ns3/net-device.h"
#include "ns3/traffic-control-layer.h"

namespace ns3
{

class Node;

/**
 * \ingroup network
 *
 * \brief Traffic Manager Helper classes
 *
 * only enable Install.
 */
class TrafficManagerHelper : public Object
{
  public:
    /**
     * Constructor: Create a new SwitchMmuHelper.
     */
    TrafficManagerHelper(TrafficManager::RouterConfig routerConfig);

    /**
     * Destroy a SwitchMmuHelper.
     */
    virtual ~TrafficManagerHelper();

    /**
     * Install SwitchMmu at a Node.
     */
    Ptr<TrafficManager> Install(Ptr<Node> node);

    /**
     * Install SwitchMmu for every Node in NodeContainer.
     */
    // TODO: return a switch mmu container
    void Install(NodeContainer c);
  private:
    void Setup();

    ObjectFactory m_mmuFactory;
    ObjectFactory m_offChipBufferFactory;
    ObjectFactory m_onChipBufferFactory;
    ObjectFactory m_sramBufferPoolFactory;
    ObjectFactory m_writeBufferPoolFactory;
    ObjectFactory m_dramBufferPoolFactory;
    ObjectFactory m_voqManagerFactory;
    ObjectFactory m_oqManagerFactory;
    ObjectFactory m_admissionControlFactory;
    ObjectFactory m_evictionControlFactory;
    ObjectFactory m_memorySystemFactory;

    TrafficManager::RouterConfig m_routerConfig;    
};

} // namespace ns3

#endif /* SWITCH_MMU_HELPER_H */
