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
 *         n1            n6
 *            \        /
 *  200Gbps,   \      /   100Gbps,
 *  1ms     .   \    /  . 1ms
 *          .     n0    .
 *          .   /    \  .
 *             /      \
 *            /        \
 *         n5            n10
 *
 * - all net devices are reorder-point-to-point net devices
 * - all links are point-to-point links with indicated one-way BW/delay
 * - DropTail queues with backpressure from NetDeviceQueueInterface
 * - Traffic: n1-n5 send 1-to-1 traffic to n6-n10. Traffic from n1-n4 is 200Gbps
 *            congested flow to LP queue, n5 starts 200Gbps burst flow to HP queue
 *            when congested flow reaches steady state.
 *            SP scheduling between HP and LP queue.
 */
#include "../helper/fullmesh-star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"
#include "../applications/fullmesh-helper.h"

using namespace ns3;

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc710 : public FullmeshStarSimHelper
{
    uint32_t qNum = 800;
  public:
    StarSimHelperTc710(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc710() override;

    void SetupRouterQueueDisc() override;
    void SetupRouterPacketFilter() override;
    void CreateTopology() override;
    void CreateTraffic() override;
    void SetupHostQueueDisc() override;
};

StarSimHelperTc710::StarSimHelperTc710(std::string simName, Time start, Time stop)
    : FullmeshStarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc710::~StarSimHelperTc710()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc710::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);
    TrafficControlHelper tcHelper;
    // Never drop packets inside the host queue
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 100 * GetMaxCwnd())));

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
StarSimHelperTc710::CreateTopology()
{
    NS_LOG_FUNCTION(this);
    m_hub = CreateObject<Node>();
    m_spokes.Create(m_nSpokes);

    PointToPointReorderHelper sendP2pHelper;
    sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(m_sendLinkCapacity));
    sendP2pHelper.SetChannelAttribute("Delay", TimeValue(m_sendLinkDelay));
    sendP2pHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(m_reorderQueueSize));
    sendP2pHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    PointToPointReorderHelper recvP2pHelper;
    recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("400Gbps")));
    recvP2pHelper.SetChannelAttribute("Delay", TimeValue(m_recvLinkDelay));
    recvP2pHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(m_reorderQueueSize));
    recvP2pHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    NS_LOG_LOGIC("Install links");
    for (uint32_t i = 0; i < m_nReceivers; ++i)
    {
        if (i == 2) {
            recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("200Gbps")));
        }
        else if (i == 4) {
            recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("100Gbps")));
        }
        NetDeviceContainer nd = recvP2pHelper.Install(m_hub, m_spokes.Get(i), false);
        m_hubDevices.Add(nd.Get(0));
        m_spokeDevices.Add(nd.Get(1));
    }

    for (uint32_t i = m_nReceivers; i < m_nSpokes; ++i)
    {
        if (i == m_nReceivers + 2) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("200Gbps")));
        }
        else if (i == m_nReceivers + 4) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("100Gbps")));
        }
        NetDeviceContainer nd = sendP2pHelper.Install(m_hub, m_spokes.Get(i), false);
        m_hubDevices.Add(nd.Get(0));
        m_spokeDevices.Add(nd.Get(1));
    }

    NS_LOG_LOGIC("Install Internet stack");
    InternetStackHelper stackHelper;
    stackHelper.Install(m_hub);
    stackHelper.Install(m_spokes);

    NS_LOG_LOGIC("Assign addresses");
    Ipv4AddressHelper addrHelper("10.1.1.0", "255.255.255.0");
    for (uint32_t i = 0; i < m_spokes.GetN(); ++i)
    {
        m_hubInterfaces.Add(addrHelper.Assign(m_hubDevices.Get(i)));
        m_spokeInterfaces.Add(addrHelper.Assign(m_spokeDevices.Get(i)));
        addrHelper.NewNetwork();
    }
}

void
StarSimHelperTc710::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t dport = 0; dport < 65535; dport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetZero(),
                                        Ipv4Address::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        dport,
                                        dport,
                                        (dport % 1000) / 8); // (dport % 1000) / 8
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetZero(),
                                        Ipv4Address::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            l2Qdisc->AddPacketFilter(l2Filter);

            for (uint32_t l3id = 0; l3id < l2Qdisc->GetNQueueDiscClasses(); l3id++)
            {
                // layer 3 (rc)
                Ptr<QueueDiscClass> l3Cls = l2Qdisc->GetQueueDiscClass(l3id);
                Ptr<QueueDisc> l3Qdisc = l3Cls->GetQueueDisc();
                Ptr<FiveTuplePacketFilter> l3Filter = CreateObject<FiveTuplePacketFilter>();
                for (uint32_t dport = 0; dport < 65535; dport++) {
                    l3Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                                Ipv4Address::GetZero(),
                                                Ipv4Address::GetZero(),
                                                Ipv4Mask::GetZero(),
                                                Ipv4Mask::GetZero(),
                                                0,
                                                0xffff,
                                                dport,
                                                dport,
                                                dport % 8 > 2 ? 1 : 0);
                }
                l3Qdisc->AddPacketFilter(l3Filter);

                for (uint32_t l4id = 0; l4id < l3Qdisc->GetNQueueDiscClasses(); l4id++)
                {
                    // layer 4 (prio)
                    Ptr<QueueDiscClass> l4Cls = l3Qdisc->GetQueueDiscClass(l4id);
                    Ptr<QueueDisc> l4Qdisc = l4Cls->GetQueueDisc();
                    Ptr<FiveTuplePacketFilter> l4Filter = CreateObject<FiveTuplePacketFilter>();
                    for (uint32_t dport = 0; dport < 65535; dport++) {
                        l4Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                                    Ipv4Address::GetZero(),
                                                    Ipv4Address::GetZero(),
                                                    Ipv4Mask::GetZero(),
                                                    Ipv4Mask::GetZero(),
                                                    0,
                                                    0xffff,
                                                    dport,
                                                    dport,
                                                    dport % 8 > 2 ? (dport % 8) - 3 : (dport % 8));
                        }
                    l4Qdisc->AddPacketFilter(l4Filter);
                }
            }
        }
    }
}

void
StarSimHelperTc710::SetupRouterQueueDisc()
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

    uint32_t sqNum = 100;
    DataRate shapeRate = DataRate("10Gbps");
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
                sqQdisc->SetAttribute ("Burst", UintegerValue (10000));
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

void
StarSimHelperTc710::CreateTraffic()
{
    NS_LOG_FUNCTION(this);
    uint16_t listenPort = 1000;
    uint16_t size = m_fullmeshSocket.size();
    for (uint32_t i = 0; i < size; i ++)
    {
        uint32_t length = m_fullmeshSocket[i].size();
        for (uint32_t sid = 0; sid < length; sid++)
        {
            listenPort = listenPort + 1000;

            FullmeshHelper fullmeshHelper("ns3::UdpSocketFactory");

            if (m_socketType == "tcp")
            {
                fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::TcpSocketFactory"));
                if (m_pktSize) {
                    fullmeshHelper.SetAttribute("SendSize", UintegerValue(m_pktSize));
                } else {
                    fullmeshHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
                }
            }
            else
            {
                fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::UdpSocketFactory"));
                if (m_pktSize) {
                    fullmeshHelper.SetAttribute("SendSize", UintegerValue(m_pktSize));
                } else {
                    fullmeshHelper.SetAttribute("SendSize", UintegerValue(UDPPAYLOAD_BYTES));
                }
            }
            fullmeshHelper.SetAttribute("MaxBytes", UintegerValue(0));
            ApplicationContainer sourceApp = fullmeshHelper.Install(m_spokes.Get(m_fullmeshSocket[i][sid] + m_nReceivers));
            Ptr<FullmeshApplication> fullmeshApp = DynamicCast<FullmeshApplication>(sourceApp.Get(0));

            ApplicationContainer sinkApp;

            for (uint32_t rid = 0; rid < length; rid++)
            {
                for (uint32_t q = 0; q < qNum; q++) {
                    Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort + q));
                    AddressValue recvAddress(
                        InetSocketAddress(m_spokeInterfaces.GetAddress(m_fullmeshSocket[i][rid]), listenPort + q));
                    if (m_socketType == "tcp")
                    {
                        PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
                        sinkApp = sinkHelper.Install(m_spokes.Get(m_fullmeshSocket[i][rid]));
                    }
                    else
                    {
                        PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
                        sinkApp = sinkHelper.Install(m_spokes.Get(m_fullmeshSocket[i][rid]));
                    }
                    sinkApp.Start(m_startTime);
                    sinkApp.Stop(m_stopTime);
                    m_sinkApps.push_back(sinkApp);

                    fullmeshApp->AddRemote(recvAddress.Get(), m_fullmeshWeight[i][rid]);
                }
            }
            sourceApp.Start(m_startTime);
            sourceApp.Stop(m_stopTime);
            m_sourceApps.push_back(sourceApp);
        }
    }


    // normal flow.
    uint16_t baseListenPort = 512;

    for (auto& flow : m_flows)
    {
        NS_LOG_LOGIC(flow);
        uint16_t listenPort = baseListenPort + m_spokes.Get(flow.dstId)->GetNApplications();
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        ApplicationContainer sinkApp;

        AddressValue recvAddress(
            InetSocketAddress(m_spokeInterfaces.GetAddress(flow.dstId), listenPort));
        ApplicationContainer sourceApp;
        if (m_socketType == "tcp")
        {
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(flow.dstId));
            uint32_t payload = flow.pktSize ? flow.pktSize : TCPPAYLOAD_BYTES;

            BulkSendHelper tcpSendHelper("ns3::TcpSocketFactory", Address());
            tcpSendHelper.SetAttribute("Remote", recvAddress);
            tcpSendHelper.SetAttribute("SendSize", UintegerValue(payload));
            tcpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            sourceApp = tcpSendHelper.Install(m_spokes.Get(flow.srcId));
        }
        else
        {
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(flow.dstId));
            int32_t payload = flow.pktSize ? flow.pktSize : UDPPAYLOAD_BYTES;

            OnOffHelper udpSendHelper("ns3::UdpSocketFactory", Address());
            udpSendHelper.SetAttribute("Remote", recvAddress);
            udpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            udpSendHelper.SetConstantRate(ConvertPhyRateToAppRate(flow.rate), payload);
            udpSendHelper.SetAttribute("OnTime", StringValue(flow.onTime));
            udpSendHelper.SetAttribute("OffTime", StringValue(flow.offTime));
            sourceApp = udpSendHelper.Install(m_spokes.Get(flow.srcId));
        }

        sinkApp.Start(flow.startTime);
        sinkApp.Stop(flow.stopTime);
        sourceApp.Start(flow.startTime);
        sourceApp.Stop(flow.stopTime);
        m_sinkApps.push_back(sinkApp);
        m_sourceApps.push_back(sourceApp);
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
    uint64_t flowSize = 9600;
    uint64_t burstNum = 1;

    cmd.AddValue("FlowSize", "The Packet Size of a fullmesh flow", flowSize);
    cmd.AddValue("BurstNum", "The Fullmesh burstnum.", burstNum);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 24;
    uint32_t numReceivers = 12;
    DataRate recvLinkCapacity = DataRate("400Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("400Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    std::string name = "test3-tc7-10";
    std::string fs = "-" + std::to_string(flowSize);

    fs = fs + std::to_string(burstNum);
    name.append(fs);

    hb::StarSimHelperTc710 simHelper(name, Seconds(1), Seconds(1.1));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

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

    // than the fullmesh flow in.
    std::vector<std::vector<int>> burstSize = {{1, 1}, {1, 1}, {1, 1, 1, 1, 1, 1, 1, 1}};
    for (uint32_t i = 0; i < burstSize.size(); i++)
    {
        for (uint32_t j = 0; j < burstSize[i].size(); j++)
        {
            burstSize[i][j] = burstSize[i][j] * burstNum;
        }
    }

    std::vector<std::vector<int>> fullmeshSocketIndex = {{0, 1}, {2, 3}, {4, 5, 6, 7, 8, 9, 10, 11}};
    simHelper.SetUpFullMeshTraffic(&fullmeshSocketIndex, &burstSize);

    simHelper.SetPktSize(flowSize);
    Config::SetDefault("ns3::PointToPointNetDevice::Mtu", UintegerValue(10000));

    simHelper.Run();

    return 0;
}

