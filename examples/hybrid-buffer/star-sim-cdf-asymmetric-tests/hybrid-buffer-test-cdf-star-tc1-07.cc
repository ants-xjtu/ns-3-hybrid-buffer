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

class StarSimHelperTc107 : public StarSimHelper
{
  public:
    StarSimHelperTc107(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc107() override;

    void SetupRouterPacketFilter() override;
    void SetupRouterQueueDisc() override;
    void SetupHostQueueDisc() override;

    uint32_t sqNum;
};

StarSimHelperTc107::StarSimHelperTc107(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc107::~StarSimHelperTc107()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc107::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);
    TrafficControlHelper tcHelper;
    // Never drop packets inside the host queue
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 20 * GetMaxCwnd())));

    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        NS_LOG_LOGIC("Install traffic control on host " << i);

        // Delete the existing root qdisc
        // The root queue qidsc was installed when assigning IP addresses
        Ptr<Node> node = m_spokes.Get(i);
        Ptr<NetDevice> dev = node->GetDevice(0);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        tc->DeleteRootQueueDiscOnDevice(dev);

        tcHelper.Install(dev);
    }
}

void
StarSimHelperTc107::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
        {
            for (uint32_t p = 0; p < 800; p++)
            {
                rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                            m_spokeInterfaces.GetAddress(sid),
                                            m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                            Ipv4Mask::GetOnes(),
                                            Ipv4Mask::GetOnes(),
                                            0,
                                            0xffff,
                                            1000u + p,
                                            1000u + p,
                                            p/8);
            }
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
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
                for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
                {
                    for (uint32_t p = 0; p < 800; p++)
                    {
                        int32_t priCls = p % 8 > 2 ? 1 : 0; 
                        l3Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                                m_spokeInterfaces.GetAddress(sid),
                                                m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                                Ipv4Mask::GetOnes(),
                                                Ipv4Mask::GetOnes(),
                                                0,
                                                0xffff,
                                                1000u + p,
                                                1000u + p,
                                                priCls);
                    }
                }
                l3Qdisc->AddPacketFilter(l3Filter);

                for (uint32_t l4id = 0; l4id < l3Qdisc->GetNQueueDiscClasses(); l4id++)
                {
                    // layer 4 (prio)
                    Ptr<QueueDiscClass> l4Cls = l3Qdisc->GetQueueDiscClass(l4id);
                    Ptr<QueueDisc> l4Qdisc = l4Cls->GetQueueDisc();
                    Ptr<FiveTuplePacketFilter> l4Filter = CreateObject<FiveTuplePacketFilter>();
                    for (uint32_t sid = m_nReceivers; sid < m_nSpokes; sid++)
                    {
                        for (uint32_t p = 0; p < 800; p++)
                        {
                            int32_t qCls = p % 8 > 2 ? ((p % 8) - 3) : (p % 8);
                            l4Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                                    m_spokeInterfaces.GetAddress(sid),
                                                    m_spokeInterfaces.GetAddress(sid - m_nReceivers),
                                                    Ipv4Mask::GetOnes(),
                                                    Ipv4Mask::GetOnes(),
                                                    0,
                                                    0xffff,
                                                    1000u + p,
                                                    1000u + p,
                                                    qCls);
                        }
                    }
                    l4Qdisc->AddPacketFilter(l4Filter);
                }
            }
        }
    }
}

void
StarSimHelperTc107::SetupRouterQueueDisc()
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
    tcHelper.SetRootQueueDisc("ns3::DrrQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(m_hubDevices);

    std::string rate = std::to_string(double(100) / double(sqNum)) + "Gbps";
    DataRate shapeRate = DataRate(rate);
    uint32_t quantum = 1;
    // Install qdiscs for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        // layer 1: rr scheduler
        Ptr<DrrQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<DrrQueueDisc>();
        rootQdisc->SetLayerId(QueueDisc::sq);

        {
            // layer 2 (sq): htbf shaper
            for (uint32_t sq = 0; sq < sqNum; sq++)
            {
                Ptr<HtbfQueueDisc> sqQdisc = CreateObject<HtbfQueueDisc> ();
                sqQdisc->SetLayerId(QueueDisc::rc);
                sqQdisc->SetAttribute ("Burst", UintegerValue (9600));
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
                                leafQdisc->SetLayerId(QueueDisc::fifo);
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
                                leafQdisc->SetLayerId(QueueDisc::fifo);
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
    std::string csvFile;
    double load = 0.85;
    uint64_t trafficDuration = 20;
    uint64_t senders = 10;
    uint64_t qNum = 1;
    std::string BM = "YSL";

    CommandLine cmd(__FILE__);
    cmd.AddValue("CDFFilePath", "CDFFilePath.", csvFile);
    cmd.AddValue("CDFNormalload", "CDFload.", load);
    cmd.AddValue("TrafficDuration", "trafficDuration.", trafficDuration);
    cmd.AddValue("BM", "BM", BM);
    cmd.AddValue("senders", "senders", senders);
    cmd.AddValue("qNum", "qNum", qNum);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 64;
    uint32_t numReceivers = 32;
    DataRate recvLinkCapacity = DataRate("100Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("200Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc107 simHelper("test-tc1-07", Seconds(0), Seconds(0.02));
    Config::SetDefault("ns3::PointToPointNetDevice::Mtu", UintegerValue(1500));
    Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(BM));
    simHelper.sqNum = qNum;

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    // normal
    for (uint32_t src = numReceivers; src < numReceivers + senders; src++)
    {
        for (uint32_t p = 0; p < qNum; p++)
        {
            uint32_t rate = rand() % 100 + 100;
            std::string senderRate = std::to_string(double(rate) / double(qNum)) + "Gbps";
            simHelper.AddFlow(src, src - numReceivers, Seconds(0), Seconds(0.02), DataRate(senderRate));
        }
    }

    simHelper.EnableHbmThroughputTracing();
    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    // simHelper.EnableQueueThroughputTracing();
    // simHelper.EnableWCacheThroughputTracing();
    // simHelper.EnableSramThroughputTracing();
    // simHelper.EnableQueueWCacheTracing();
    // simHelper.EnableQueueSramTracing();
    // simHelper.EnableQueueHbmTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

    simHelper.Run();

    return 0;
}
