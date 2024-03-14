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
 * Authors: Yuqi Liu <liuyuqi526@126.com>
 */

/*
 * Network topology
 *
 *  n1
 *     \ 120 Gb/s, 1ms
 *      \          100Gb/s, 1ms
 *       n0 -------------------------n3
 *      /
 *     / 120 Gb/s, 1ms
 *   n2
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: 120Gbps burst flow from n1 to n3, LP queue 0.
 *            120Gbps burst flow from n2 to n3, LP queue 2.
 *            WRR scheduling between 2 LP queues (3:1).
 */
#include "../helper/star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

using namespace ns3;

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc1004 : public StarSimHelper
{
  public:
    StarSimHelperTc1004(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc1004() override;

    void SetupRouterPacketFilter() override;
    void SetupRouterQueueDisc() override;
};

StarSimHelperTc1004::StarSimHelperTc1004(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc1004::~StarSimHelperTc1004()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc1004::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < 5; i++)
    {
        std::vector<uint8_t> priCls(5, 0);
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t sid = m_nReceivers; sid < m_nReceivers + 5; sid++)
        {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        m_spokeInterfaces.GetAddress(sid),
                                        m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                        Ipv4Mask::GetOnes(),
                                        Ipv4Mask::GetOnes(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (hp)
            std::vector<uint8_t> qCls(5, 0);
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t sid = m_nReceivers; sid < m_nReceivers + 5; sid++)
            {
                l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                          m_spokeInterfaces.GetAddress(sid),
                                          m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                          Ipv4Mask::GetOnes(),
                                          Ipv4Mask::GetOnes(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          0);
            }
            l2Qdisc->AddPacketFilter(l2Filter);
        }
    }

    for (uint32_t i = 5; i < m_nSpokes; i++)
    {
        std::vector<uint8_t> sqCls;
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t sid = m_nReceivers + 5; sid < m_nSpokes; sid++)
        {
            for (uint32_t p = 0; p < 20; p++)
            {
                rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            m_spokeInterfaces.GetAddress(sid),
                                            m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                            Ipv4Mask::GetOnes(),
                                            Ipv4Mask::GetOnes(),
                                            0,
                                            0xffff,
                                            1000 + p,
                                            1000 + p,
                                            p);
            }
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t sid = m_nReceivers + 5; sid < m_nSpokes; sid++)
            {
                l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                          m_spokeInterfaces.GetAddress(sid),
                                          m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                          Ipv4Mask::GetOnes(),
                                          Ipv4Mask::GetOnes(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          0);
            }
            l2Qdisc->AddPacketFilter(l2Filter);

            for (uint32_t l3id = 0; l3id < l2Qdisc->GetNQueueDiscClasses(); l3id++)
            {
                // layer 3 (rc)
                Ptr<QueueDiscClass> l3Cls = l2Qdisc->GetQueueDiscClass(l3id);
                Ptr<QueueDisc> l3Qdisc = l3Cls->GetQueueDisc();
                Ptr<FiveTuplePacketFilter> l3Filter = CreateObject<FiveTuplePacketFilter>();
                for (uint32_t sid = m_nReceivers + 5; sid < m_nSpokes; sid++)
                {
                    l3Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            m_spokeInterfaces.GetAddress(sid),
                                            m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                            Ipv4Mask::GetOnes(),
                                            Ipv4Mask::GetOnes(),
                                            0,
                                            0xffff,
                                            0,
                                            0xffff,
                                            0);
                }
                l3Qdisc->AddPacketFilter(l3Filter);

                for (uint32_t l4id = 0; l4id < l3Qdisc->GetNQueueDiscClasses(); l4id++)
                {
                    // layer 4 (prio)
                    Ptr<QueueDiscClass> l4Cls = l3Qdisc->GetQueueDiscClass(l4id);
                    Ptr<QueueDisc> l4Qdisc = l4Cls->GetQueueDisc();
                    Ptr<FiveTuplePacketFilter> l4Filter = CreateObject<FiveTuplePacketFilter>();
                    for (uint32_t sid = m_nReceivers + 5; sid < m_nSpokes; sid++)
                    {
                        l4Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                                m_spokeInterfaces.GetAddress(sid),
                                                m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                                Ipv4Mask::GetOnes(),
                                                Ipv4Mask::GetOnes(),
                                                0,
                                                0xffff,
                                                0,
                                                0xffff,
                                                0);
                    }
                    l4Qdisc->AddPacketFilter(l4Filter);
                }
            }
        }
    }
}

void
StarSimHelperTc1004::SetupRouterQueueDisc()
{
    NS_LOG_FUNCTION(this);
    // Delete the existing root qdisc
    // The root queue qidsc was installed when assigning IP addresses
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<NetDevice> dev = m_hubDevices.Get(i);
        tc->DeleteRootQueueDiscOnDevice(dev);
    }
    // 1st layer:                 rr
    // 2nd layer:             sq       sq
    // 3rd layer:            shape     ...  
    // 4th layer:       sp(hp)   wrr(lp)  
    // 5th layer: cs0, cs1, cs2  cs3, cs4, ..., cs7
    TrafficControlHelper tcHelper;

    NetDeviceContainer devs1;
    NetDeviceContainer devs2;
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        if (i < 5)
        {
            devs1.Add(m_hubDevices.Get(i));
        }
        else
        {
            devs2.Add(m_hubDevices.Get(i));
        }
    }

    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(devs1);

    // Install qdiscs for each output port
    for (uint32_t i = 0; i < 5; i++)
    {
        // layer 1: sp scheduler
        Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<PrioQueueDisc>();
        rootQdisc->SetLayerId(QueueDisc::priority);

        {
            // layer 2 (hp): sp scheduler
            Ptr<PrioQueueDisc> hpQdisc = CreateObject<PrioQueueDisc>();
            hpQdisc->SetLayerId(QueueDisc::queue);
            Ptr<QueueDiscClass> hpCls = CreateObject<QueueDiscClass>();
            hpCls->SetQueueDisc(hpQdisc);
            rootQdisc->AddQueueDiscClass(hpCls);

            {
                // layer 3 (cs0-cs2): 3 fifo queues
                for (uint32_t cs = 0; cs < 3; cs++)
                {
                    Ptr<FifoQueueDisc> leafQdisc = m_routerFifoQdiscFactory.Create<FifoQueueDisc>();
                    Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
                    leafCls->SetQueueDisc(leafQdisc);
                    hpQdisc->AddQueueDiscClass(leafCls);
                }
            }
        }

        {
            // layer 2 (lp): drr scheduler
            Ptr<DrrQueueDisc> lpQdisc = CreateObject<DrrQueueDisc>();
            lpQdisc->SetLayerId(QueueDisc::queue);
            Ptr<QueueDiscClass> lpCls = CreateObject<QueueDiscClass>();
            lpCls->SetQueueDisc(lpQdisc);
            rootQdisc->AddQueueDiscClass(lpCls);

            // layer 3 (cs3-cs7): 5 fifo queues
            {
                uint32_t quantums[5] = {2, 2, 1, 1, 1};
                for (uint32_t cs = 0; cs < 5; cs++)
                {
                    Ptr<FifoQueueDisc> leafQdisc = m_routerFifoQdiscFactory.Create<FifoQueueDisc>();
                    Ptr<DrrFlow> leafCls = CreateObject<DrrFlow>();
                    leafCls->SetQuantum(quantums[cs]);
                    leafCls->SetQueueDisc(leafQdisc);
                    lpQdisc->AddQueueDiscClass(leafCls);
                }
            }
        }
    }    

    TrafficControlHelper tcHelper1;
    tcHelper1.SetRootQueueDisc("ns3::DrrQueueDisc");
    QueueDiscContainer rootQdiscs2 = tcHelper1.Install(devs2); 

    uint32_t sqNum = 20;
    DataRate shapeRate = DataRate ("5Gbps");
    uint32_t quantum = 1;
    // Install qdiscs for each output port
    for (uint32_t i = 5; i < m_nSpokes; i++)
    {
        // layer 1: rr scheduler
        Ptr<DrrQueueDisc> rootQdisc = rootQdiscs2.Get(i - 5)->GetObject<DrrQueueDisc>();
        rootQdisc->SetLayerId(QueueDisc::sq);

        {
            // layer 2 (sq): htbf shaper
            for (uint32_t sq = 0; sq < sqNum; sq++)
            {
                Ptr<HtbfQueueDisc> sqQdisc = CreateObject<HtbfQueueDisc> ();
                sqQdisc->SetLayerId(QueueDisc::rc);
                sqQdisc->SetAttribute ("Burst", UintegerValue (5000));
                sqQdisc->SetAttribute ("Mtu", UintegerValue (1500));
                sqQdisc->SetAttribute ("Rate", DataRateValue (shapeRate));
                sqQdisc->SetAttribute ("PeakRate", DataRateValue (DataRate ("0KB/s")));
                sqQdisc->SetRootQdisc (rootQdisc);
                Ptr<DrrFlow> sqCls = CreateObject<DrrFlow>();
                sqCls->SetQuantum(quantum);
                sqCls->SetQueueDisc(sqQdisc);
                rootQdisc->AddQueueDiscClass(sqCls);

                {
                    // layer 3 (rc): sp scheduler
                    Ptr<PrioQueueDisc> rcQdisc = CreateObject<PrioQueueDisc>();
                    rcQdisc->SetLayerId(QueueDisc::priority);
                    Ptr<QueueDiscClass> rcCls = CreateObject<QueueDiscClass>();
                    rcCls->SetQueueDisc(rcQdisc);
                    sqQdisc->AddQueueDiscClass(rcCls);

                    {
                        // layer 4 (hp): sp scheduler
                        Ptr<PrioQueueDisc> hpQdisc = CreateObject<PrioQueueDisc>();
                        hpQdisc->SetLayerId(QueueDisc::queue);
                        Ptr<QueueDiscClass> hpCls = CreateObject<QueueDiscClass>();
                        hpCls->SetQueueDisc(hpQdisc);
                        rcQdisc->AddQueueDiscClass(hpCls);

                        {
                            // layer 5 (cs0-cs2): 3 fifo queues
                            for (uint32_t cs = 0; cs < 3; cs++)
                            {
                                Ptr<FifoQueueDisc> leafQdisc = m_routerFifoQdiscFactory.Create<FifoQueueDisc>();
                                Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
                                leafCls->SetQueueDisc(leafQdisc);
                                hpQdisc->AddQueueDiscClass(leafCls);
                            }
                        }
                    }

                    {
                        // layer 4 (lp): drr scheduler
                        Ptr<DrrQueueDisc> lpQdisc = CreateObject<DrrQueueDisc>();
                        lpQdisc->SetLayerId(QueueDisc::queue);
                        Ptr<QueueDiscClass> lpCls = CreateObject<QueueDiscClass>();
                        lpCls->SetQueueDisc(lpQdisc);
                        rcQdisc->AddQueueDiscClass(lpCls);

                        // layer 5 (cs3-cs7): 5 fifo queues
                        {
                            uint32_t quantums[5] = {2, 2, 1, 1, 1};
                            for (uint32_t cs = 0; cs < 5; cs++)
                            {
                                Ptr<FifoQueueDisc> leafQdisc = m_routerFifoQdiscFactory.Create<FifoQueueDisc>();
                                Ptr<DrrFlow> leafCls = CreateObject<DrrFlow>();
                                leafCls->SetQuantum(quantums[cs]);
                                leafCls->SetQueueDisc(leafQdisc);
                                lpQdisc->AddQueueDiscClass(leafCls);
                            }
                        }
                    }
                } 
            }
        }
    }
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    // LogComponentEnable("HybridBufferTest", LOG_LEVEL_ALL);
    // LogComponentEnable("SimHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("StarSimHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("SwitchMmu", LOG_LEVEL_ALL);
    // LogComponentEnable("OffChipBuffer", LOG_LEVEL_ALL);
    // LogComponentEnable("PointToPointReorderNetDevice", LOG_LEVEL_ALL);
    // LogComponentEnable("PointToPointReorderHelper", LOG_LEVEL_ALL);
    // LogComponentEnable("PrioQueueDisc", ns3::LOG_LEVEL_ALL);
    // LogComponentEnable("DrrQueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("FifoQueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("QueueDisc", LOG_LEVEL_ALL);
    // LogComponentEnable("FiveTuplePacketFilter", LOG_LEVEL_ALL);
    // LogComponentEnable("TrafficControlLayer", LOG_LEVEL_ALL);
    // LogComponentEnable("PacketSink", LOG_LEVEL_ALL);

    CommandLine cmd(__FILE__);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 40;
    uint32_t numReceivers = 20;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("120Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc1004 simHelper("test3-tc10-04", Seconds(0), Seconds(1.3));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    for (uint32_t src = numReceivers; src < numReceivers + 5; src++)
    {
        simHelper.AddFlow(src, src - numReceivers, Seconds(1), Seconds(1.3));
    }

    for (uint32_t src = numReceivers + 5; src < numSpokes; src++)
    {
        for (uint32_t p = 0; p < 20; p++)
        {
            simHelper.AddFlow(src, src - numReceivers, Seconds(1), Seconds(1.3), DataRate("6Gbps"));
        }
    }

    simHelper.EnableHbmThroughputTracing();
    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    simHelper.EnableWCacheThroughputTracing();
    simHelper.EnableSramThroughputTracing();
    simHelper.EnableQueueWCacheTracing();
    simHelper.EnableQueueSramTracing();
    simHelper.EnableQueueHbmTracing();

    simHelper.Run();

    return 0;
}
