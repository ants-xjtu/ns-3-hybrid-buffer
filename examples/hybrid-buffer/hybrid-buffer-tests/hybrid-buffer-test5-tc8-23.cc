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
 *          Guangyu Peng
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

uint32_t gSqNum = 100;

std::string gBmAlgorithm = "HW";
std::string gPacketFilter = "cs7";
uint64_t flowSize = 512;
uint64_t burstNum = 1;
bool gExitOnDrop = false;

Time gEndTime = MilliSeconds(20);

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferTest");

class StarSimHelperTc823 : public FullmeshStarSimHelper
{
  public:
    StarSimHelperTc823(std::string simName, Time start = Seconds(0), Time stop = Seconds(1));
    ~StarSimHelperTc823() override;

    void SetupPacketFilterCS7();
    void SetupPacketFilterBE();
    void SetupPacketFilter8COS();

    void SetupSwitch() override;
    void SetupRouterQueueDisc() override;
    void SetupRouterPacketFilter() override;
    void CreateTopology() override;
    void CreateTraffic() override;
};

StarSimHelperTc823::StarSimHelperTc823(std::string simName, Time start, Time stop)
    : FullmeshStarSimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);
}

StarSimHelperTc823::~StarSimHelperTc823()
{
    NS_LOG_FUNCTION(this);
}

void
StarSimHelperTc823::SetupSwitch()
{
    StarSimHelper::SetupSwitch();
    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
    mmu->SetMemType(SwitchMmu::ONOFFCHIP);
    if ("HW" == gBmAlgorithm || "FLOWTYPEORIENTED" == gBmAlgorithm || gBmAlgorithm == "YSL")
    {
        Config::SetDefault("ns3::SwitchMmu::BMAlgorithm", StringValue(gBmAlgorithm));
    }
    else
    {
        NS_ABORT_MSG("Unknown BM Algorithm: " << gBmAlgorithm);
    }

    // Set port rate type
    for (uint32_t port = 0; port < 2; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps800);
    }
    for (uint32_t port = 2; port < 4; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps400);
    }
    for (uint32_t port = 4; port < m_nReceivers; port++) {
        mmu->SetPortRateType(port, SwitchMmu::Gbps100);
    }
}

void
StarSimHelperTc823::CreateTopology()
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
        else if (i == 24) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("400Gbps")));
        }
        else if (i == 25) {
            sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("80Gbps")));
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
StarSimHelperTc823::SetupPacketFilterCS7()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();

        for (uint32_t sport = 0; sport <= 65535; sport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        sport,
                                        sport,
                                        0,
                                        0xffff,
                                        (sport % (1*gSqNum)));
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                      Ipv4Address::GetAny(),
                                      Ipv4Address::GetAny(),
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
                l3Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                          Ipv4Address::GetAny(),
                                          Ipv4Address::GetAny(),
                                          Ipv4Mask::GetZero(),
                                          Ipv4Mask::GetZero(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          0);
                l3Qdisc->AddPacketFilter(l3Filter);

                for (uint32_t l4id = 0; l4id < l3Qdisc->GetNQueueDiscClasses(); l4id++)
                {
                    // layer 4 (prio)
                    Ptr<QueueDiscClass> l4Cls = l3Qdisc->GetQueueDiscClass(l4id);
                    Ptr<QueueDisc> l4Qdisc = l4Cls->GetQueueDisc();
                    Ptr<FiveTuplePacketFilter> l4Filter = CreateObject<FiveTuplePacketFilter>();
                    l4Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                              Ipv4Address::GetAny(),
                                              Ipv4Address::GetAny(),
                                              Ipv4Mask::GetZero(),
                                              Ipv4Mask::GetZero(),
                                              0,
                                              0xffff,
                                              0,
                                              0xffff,
                                              0);
                    l4Qdisc->AddPacketFilter(l4Filter);
                }
            }
        }
    }
}

void
StarSimHelperTc823::SetupPacketFilterBE()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();

        for (uint32_t sport = 0; sport <= 65535; sport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        sport,
                                        sport,
                                        0,
                                        0xffff,
                                        (sport % (1*gSqNum)));
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                      Ipv4Address::GetAny(),
                                      Ipv4Address::GetAny(),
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
                l3Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                          Ipv4Address::GetAny(),
                                          Ipv4Address::GetAny(),
                                          Ipv4Mask::GetZero(),
                                          Ipv4Mask::GetZero(),
                                          0,
                                          0xffff,
                                          0,
                                          0xffff,
                                          1);
                l3Qdisc->AddPacketFilter(l3Filter);

                for (uint32_t l4id = 0; l4id < l3Qdisc->GetNQueueDiscClasses(); l4id++)
                {
                    // layer 4 (prio)
                    Ptr<QueueDiscClass> l4Cls = l3Qdisc->GetQueueDiscClass(l4id);
                    Ptr<QueueDisc> l4Qdisc = l4Cls->GetQueueDisc();
                    Ptr<FiveTuplePacketFilter> l4Filter = CreateObject<FiveTuplePacketFilter>();
                    l4Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                              Ipv4Address::GetAny(),
                                              Ipv4Address::GetAny(),
                                              Ipv4Mask::GetZero(),
                                              Ipv4Mask::GetZero(),
                                              0,
                                              0xffff,
                                              0,
                                              0xffff,
                                              4);
                    l4Qdisc->AddPacketFilter(l4Filter);
                }
            }
        }
    }
}

void
StarSimHelperTc823::SetupPacketFilter8COS()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficControlLayer> tc = m_hub->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_hubDevices.Get(i));
        // root classify rule
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        
        for (uint32_t sport = 0; sport <= 65535; sport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        sport,
                                        sport,
                                        0,
                                        0xffff,
                                        (sport % (8*gSqNum)) / 8);
        }
        rootQdisc->AddPacketFilter(rootFilter);

        for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
        {
            // layer 2 (sq)
            Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
            Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
            Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
            l2Filter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                      Ipv4Address::GetAny(),
                                      Ipv4Address::GetAny(),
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
                for (uint32_t dport = 0; dport <= 65535; dport++) {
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
                    for (uint32_t dport = 0; dport <= 65535; dport++) {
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
StarSimHelperTc823::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    if ("be" == gPacketFilter) {
        SetupPacketFilterBE();
    }
    else if ("cs7" == gPacketFilter) {
        SetupPacketFilterCS7();
    }
    else if ("8cos" == gPacketFilter) {
        SetupPacketFilter8COS();
        Set8Cos();
    }
    else {
        NS_ABORT_MSG("Unknown Packet Filter: " << gPacketFilter);
    }
}

void
StarSimHelperTc823::SetupRouterQueueDisc()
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
    // 4th layer:       sp(hp)   sp(lp)  
    // 5th layer: cs0, cs1, cs2  cs3, cs4, ..., cs7
    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::DrrQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(m_hubDevices);

    DataRate shapeRate = DataRate("400Gbps");
    uint32_t quantum = 1;
    uint32_t burstNum = 2;
    uint32_t cosNum = 1;
    if (m_is8Cos) cosNum = 8;
    // Install qdiscs for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        if (i == 0)
        {
            burstNum = 10;
            shapeRate = DataRate("400Gbps");
        }
        if (i == 1)
        {
            burstNum = 2;
            shapeRate = DataRate("400Gbps");
        }
        if (i == 2) shapeRate = DataRate("200Gbps");
        if (i == 4)
        {
            shapeRate = DataRate("100Gbps");
            burstNum = 8;
        }

        // layer 1: rr scheduler
        Ptr<DrrQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<DrrQueueDisc>();
        rootQdisc->SetLayerId(QueueDisc::sq);

        {
            // layer 2 (sq): htbf shaper
            for (uint32_t sq = 0; sq < gSqNum; sq++)
            {
                Ptr<HtbfQueueDisc> sqQdisc = CreateObject<HtbfQueueDisc> ();
                sqQdisc->SetLayerId(QueueDisc::rc);
                sqQdisc->SetAttribute ("Burst", UintegerValue (flowSize*burstNum*cosNum));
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
                        // layer 4 (lp): sp scheduler
                        Ptr<PrioQueueDisc> lpQdisc = CreateObject<PrioQueueDisc>();
                        lpQdisc->SetLayerId(QueueDisc::queue);
                        Ptr<QueueDiscClass> lpCls = CreateObject<QueueDiscClass>();
                        lpCls->SetQueueDisc(lpQdisc);
                        rcQdisc->AddQueueDiscClass(lpCls);

                        // layer 5 (cs3-cs7): 5 fifo queues
                        {
                            for (uint32_t cs = 0; cs < 5; cs++)
                            {
                                Ptr<FifoQueueDisc> leafQdisc = m_routerFifoQdiscFactory.Create<FifoQueueDisc>();
                                Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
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
StarSimHelperTc823::CreateTraffic()
{
    NS_LOG_FUNCTION(this);
    FullmeshStarSimHelper::CreateTraffic();

    FullmeshHelper fullmeshHelper("ns3::UdpSocketFactory");
    if (m_socketType == "tcp")
    {
        fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::TcpSocketFactory"));
        if (m_pktSize) {
            uint32_t protoSize = PPPHDR_BYTES + IPHDR_BYTES + TCPHDR_BYTES;
            uint32_t sendSize = m_pktSize > protoSize ? m_pktSize-protoSize : m_pktSize;
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(sendSize));
        } else {
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
        }
    }
    else
    {
        fullmeshHelper.SetAttribute("Protocol", StringValue("ns3::UdpSocketFactory"));
        if (m_pktSize) {
            uint32_t protoSize = PPPHDR_BYTES + IPHDR_BYTES + UDPHDR_BYTES;
            uint32_t sendSize = m_pktSize > protoSize ? m_pktSize-protoSize : m_pktSize;
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(sendSize));
        } else {
            fullmeshHelper.SetAttribute("SendSize", UintegerValue(UDPPAYLOAD_BYTES));
        }
    }
    fullmeshHelper.SetAttribute("MaxBytes", UintegerValue(0));

    std::vector<Address> recvAddress;
    uint16_t listenPortBase = 1008;
    for (uint16_t listenPort = listenPortBase; listenPort < listenPortBase+8; listenPort++)
    {
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        Address sinkAddress(InetSocketAddress(m_spokeInterfaces.GetAddress(0), listenPort));

        ApplicationContainer sinkApp;
        if (m_socketType == "tcp")
        {
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(0));
        }
        else
        {
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_spokes.Get(0));
        }
        sinkApp.Start(m_startTime);
        sinkApp.Stop(m_stopTime);
        m_sinkApps.push_back(sinkApp);

        recvAddress.push_back(sinkAddress);
    }

    ApplicationContainer sourceApp2 = fullmeshHelper.Install(m_spokes.Get(25));
    Ptr<FullmeshApplication> fullmeshApp2 = DynamicCast<FullmeshApplication>(sourceApp2.Get(0));
    sourceApp2.Start(m_startTime);
    sourceApp2.Stop(m_stopTime);
    m_sourceApps.push_back(sourceApp2);

    for (uint32_t sqCnt = 0; sqCnt < m_sqNum; sqCnt++) {
        if (m_is8Cos) {
            for (uint32_t addrCnt = 0; addrCnt < 8; addrCnt++) {
                fullmeshApp2->AddRemote(recvAddress[addrCnt]);
            }
        }
        else {
            fullmeshApp2->AddRemote(recvAddress[0]);
        }
    }
}

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    CommandLine cmd(__FILE__);
    cmd.AddValue("bm", "The buffer management algorithm", gBmAlgorithm);
    cmd.AddValue("pf", "The router packet filter strategy: be, cs7, 8cos", gPacketFilter);
    cmd.AddValue("FlowSize", "The Packet Size of a fullmesh flow", flowSize);
    cmd.AddValue("BurstNum", "The Fullmesh burstnum.", burstNum);
    cmd.AddValue("ExitOnDrop", "Enable exit on drop.", gExitOnDrop);
    cmd.Parse(argc, argv);

    uint32_t numSpokes = 26;
    uint32_t numReceivers = 12;
    DataRate recvLinkCapacity = DataRate("400Gbps");
    Time recvLinkDelay = MicroSeconds(1);
    DataRate sendLinkCapacity = DataRate("400Gbps");
    Time sendLinkDelay = MicroSeconds(1);

    hb::StarSimHelperTc823 simHelper("test5-tc8-23-"+gPacketFilter+"-"+gBmAlgorithm+"-"+
                                     std::to_string(flowSize)+"-"+std::to_string(burstNum), 
                                     Seconds(0), gEndTime);
    simHelper.SetReorderQueueSize(QueueSize("1p"));

    simHelper.ConfigTopology(numSpokes,
                             numReceivers,
                             recvLinkCapacity,
                             recvLinkDelay,
                             sendLinkCapacity,
                             sendLinkDelay);

    if (gExitOnDrop) simHelper.EnableExitOnDrop();
    for (uint32_t port = 1; port < numReceivers; port++)
    {
        for (uint32_t pri = 0; pri < 2; pri++)
        {
            for (uint32_t queue = 0; queue < 8; queue++)
            {
                simHelper.AddQueueToCheckDrop(port, pri, queue);
            }
        }
    }
    if (gPacketFilter == "8cos")
    {
        for (uint32_t queue = 0; queue < 3; queue++)
        {
            simHelper.AddQueueToCheckDrop(0, 0, queue);
        }
        for (uint32_t queue = 0; queue < 3; queue++)
        {
            simHelper.AddQueueToCheckDrop(0, 1, queue);
        }
    }

    simHelper.EnableBufferUsageTracing();
    simHelper.EnableBmResultTracing();
    simHelper.EnablePortThroughputTracing();
    simHelper.EnableQueueThroughputTracing();
    simHelper.EnableDramRowBufferTracing();
    simHelper.EnablePacketTracing();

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

    simHelper.SetSqNum(gSqNum);

    simHelper.Run();

    return 0;
}

