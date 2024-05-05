#include "leaf-spine-sim-helper.h"

#include "ns3/internet-stack-helper.h"

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("LeafSpineSimHelper");

LeafSpineSimHelper::LeafSpineSimHelper(std::string simName, Time start, Time stop)
    : MultiNodeBase(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_routerFifoQdiscFactory.SetTypeId("ns3::FifoQueueDisc");
    m_routerFifoQdiscFactory.Set("MaxSize", QueueSizeValue(QueueSize("100000000p")));

    m_rvNormalFlowInterval = nullptr;
    m_rvNormalFlowSizeCdf = nullptr;
    m_rvBurstFlowSizeCdf = nullptr;
    m_rvBurstFlowInterval = nullptr;

    m_normalLoad = 0;
    m_burstLoad = 0;

    Initialize();
}

LeafSpineSimHelper::~LeafSpineSimHelper()
{
    NS_LOG_FUNCTION(this);
}

void
LeafSpineSimHelper::Finish()
{
    NS_LOG_FUNCTION(this);
}

void
LeafSpineSimHelper::AttachMemorySystem()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
        Ptr<MemorySystem> memorySystem = mmu->GetMemorySystem();
        m_multi_node_sim->AddMemorySystem(memorySystem);
    }
    
    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
        Ptr<MemorySystem> memorySystem = mmu->GetMemorySystem();
        m_multi_node_sim->AddMemorySystem(memorySystem);
    }
}

void
LeafSpineSimHelper::ConfigTopology() 
{
    NS_LOG_FUNCTION(this);

    ConfigTopology(4, 9, 16, DataRate("40Gbps"), DataRate("10Gbps"), NanoSeconds(200), NanoSeconds(200 + 20 * 1000));
}

void
LeafSpineSimHelper::ConfigTopology(uint32_t nSpines, uint32_t nLeaves, uint32_t nServersPerLeaf,
                                   DataRate coreLinkCapacity, DataRate edgeLinkCapacity, 
                                   Time coreLinkDelay, Time edgeLinkDelay)
{
    NS_LOG_FUNCTION(this << nSpines << nLeaves << nServersPerLeaf << coreLinkCapacity
                         << edgeLinkCapacity << coreLinkDelay << edgeLinkDelay);
    m_nSpines = nSpines;
    m_nLeaves = nLeaves;
    m_nServersPerLeaf = nServersPerLeaf;
    m_coreLinkCapacity = coreLinkCapacity;
    m_edgeLinkCapacity = edgeLinkCapacity;
    m_coreLinkDelay = coreLinkDelay;
    m_edgeLinkDelay = edgeLinkDelay;
    
    m_spineDevices.resize(m_nSpines);
    m_leafDevices.resize(m_nLeaves);
    m_serverDevices.resize(m_nLeaves * m_nServersPerLeaf);

    m_spineInterfaces.resize(m_nSpines);
    m_leafInterfaces.resize(m_nLeaves);
    m_serverInterfaces.resize(m_nLeaves * m_nServersPerLeaf);
}

void
LeafSpineSimHelper::CreateTopology()
{
    NS_LOG_FUNCTION(this);

    m_spines.Create(m_nSpines);
    m_leaves.Create(m_nLeaves);   
    m_servers.Create(m_nServersPerLeaf * m_nLeaves);    

    PointToPointReorderHelper coreLinkHelper;
    coreLinkHelper.SetDeviceAttribute("DataRate", DataRateValue(m_coreLinkCapacity));
    coreLinkHelper.SetChannelAttribute("Delay", TimeValue(m_coreLinkDelay));
    coreLinkHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize(m_reorderQueueSize)));
    coreLinkHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));
    
    PointToPointReorderHelper edgeLinkHelper;
    edgeLinkHelper.SetDeviceAttribute("DataRate", DataRateValue(m_edgeLinkCapacity));
    edgeLinkHelper.SetChannelAttribute("Delay", TimeValue(m_edgeLinkDelay));
    edgeLinkHelper.SetQueueA("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize(m_reorderQueueSize)));
    edgeLinkHelper.SetQueueB("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    NS_LOG_LOGIC("Install links");
    uint32_t serverId = 0;
    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        for (uint32_t j = 0; j < m_nServersPerLeaf; j++)
        {
            NetDeviceContainer nd = edgeLinkHelper.Install(m_leaves.Get(i), m_servers.Get(serverId), false);
            m_serverDevices[serverId].Add(nd.Get(1));
            m_leafDevices[i].Add(nd.Get(0));
            serverId++;
        }
    }    

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        for (uint32_t j = 0; j < GetLeafCount(); j++)
        {
            NetDeviceContainer nd = coreLinkHelper.Install(m_leaves.Get(j), m_spines.Get(i), true);
            m_leafDevices[j].Add(nd.Get(0));
            m_spineDevices[i].Add(nd.Get(1));
        }
    }

    NS_LOG_LOGIC("Install Internet Stack");
    InternetStackHelper stackHelper;
    Ipv4GlobalRoutingHelper globalRouting;
    Ipv4ListRoutingHelper list;
    list.Add(globalRouting, 0);
    stackHelper.SetRoutingHelper(list);

    stackHelper.Install(m_spines);    
    stackHelper.Install(m_leaves);
    stackHelper.Install(m_servers);

    Ipv4Address network = Ipv4Address("10.0.0.0");
    Ipv4Mask mask = Ipv4Mask("255.255.0.0");
    Ipv4AddressGenerator::Init(network, mask);
    Ipv4Address address;
    Ipv4AddressHelper addressHelper;

    for (uint32_t i = 0; i < GetLeafCount(); i++) 
    {
        address = Ipv4AddressGenerator::NextNetwork(mask);
        addressHelper.SetBase(address, mask);
        for (uint32_t j = 0; j < m_nServersPerLeaf; j++)
        {
            m_leafInterfaces[i].Add(addressHelper.Assign(m_leafDevices[i].Get(j)));
            m_serverInterfaces[j + i * m_nServersPerLeaf].Add(
                addressHelper.Assign(m_serverDevices[j + i * m_nServersPerLeaf]));
        }
    }

    address = Ipv4AddressGenerator::NextNetwork(mask);
    addressHelper.SetBase(address, mask);
    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        for (uint32_t j = 0; j < GetLeafCount(); j++)
        {
            m_spineInterfaces[i].Add(addressHelper.Assign(m_spineDevices[i].Get(j)));
            m_leafInterfaces[j].Add(
                addressHelper.Assign(m_leafDevices[j].Get(i + m_nServersPerLeaf)));
        }
    }

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();
}

void
LeafSpineSimHelper::SetupSwitch()
{
    NS_LOG_FUNCTION(this);

    SwitchMmuHelper mmuHelper(m_configPath);
    mmuHelper.Install(m_spines);
    mmuHelper.Install(m_leaves);

    uint32_t nSwitches = m_nLeaves + m_nSpines;

    m_hbmReadBytes.resize(nSwitches, 0);
    m_hbmWriteBytes.resize(nSwitches, 0);
    m_wcacheReadBytes.resize(nSwitches, 0);
    m_wcacheWriteBytes.resize(nSwitches, 0);
    m_sramReadBytes.resize(nSwitches, 0);
    m_sramWriteBytes.resize(nSwitches, 0);

    m_portSendBytes.resize(nSwitches);
    m_sqSendBytes.resize(nSwitches);
    m_queueSendBytes.resize(nSwitches);
    m_qWCacheWriteBytes.resize(nSwitches);
    m_qWCacheReadBytes.resize(nSwitches);
    m_qWCacheLength.resize(nSwitches);
    m_qSramWriteBytes.resize(nSwitches);
    m_qSramReadBytes.resize(nSwitches);
    m_qSramLength.resize(nSwitches);
    m_qHbmWriteBytes.resize(nSwitches);
    m_qHbmReadBytes.resize(nSwitches);
    m_qHbmLength.resize(nSwitches);

    for (uint32_t i = 0; i < GetSpineCount(); i++) 
    {
        Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
        for (uint64_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<PointToPointReorderNetDevice> netdev = 
                m_spineDevices[i].Get(j)->GetObject<PointToPointReorderNetDevice>();
            netdev->SetMmu(mmu);
            netdev->NotifyLinkUp();
            Ptr<NetDeviceQueueInterface> ndqi = netdev->GetObject<NetDeviceQueueInterface>();
            ndqi->SetMmu(mmu);
        }
    
        uint32_t nPorts = mmu->GetNPorts();
        uint32_t nPriority = mmu->GetNPriorities();
        uint32_t nQueue = mmu->GetNQueues();

        m_portSendBytes[i].resize(nPorts, 0);
        m_queueSendBytes[i].resize(nPorts);

        /// Queue WCache Initialize
        m_qWCacheReadBytes[i].resize(nPorts);
        m_qWCacheWriteBytes[i].resize(nPorts);
        m_qWCacheLength[i].resize(nPorts);

        /// Queue Sram Initialize
        m_qSramWriteBytes[i].resize(nPorts);
        m_qSramReadBytes[i].resize(nPorts);
        m_qSramLength[i].resize(nPorts);

        /// Queue Hbm Initialize
        m_qHbmWriteBytes[i].resize(nPorts);
        m_qHbmReadBytes[i].resize(nPorts);
        m_qHbmLength[i].resize(nPorts);
        for (uint32_t j = 0; j < nPorts; j++)
        {
            m_queueSendBytes[i][j].resize(nPriority);
            m_qWCacheReadBytes[i][j].resize(nPriority);
            m_qWCacheWriteBytes[i][j].resize(nPriority);
            m_qWCacheLength[i][j].resize(nPriority);
            /// Queue Sram Initialize
            m_qSramWriteBytes[i][j].resize(nPriority);
            m_qSramReadBytes[i][j].resize(nPriority);
            m_qSramLength[i][j].resize(nPriority);

            /// Queue Hbm Initialize
            m_qHbmWriteBytes[i][j].resize(nPriority);
            m_qHbmReadBytes[i][j].resize(nPriority);
            m_qHbmLength[i][j].resize(nPriority);
            for (uint32_t k = 0; k < nPriority; k++)
            {
                m_queueSendBytes[i][j][k].resize(nQueue, 0);
                m_qWCacheReadBytes[i][j][k].resize(nQueue, 0);
                m_qWCacheWriteBytes[i][j][k].resize(nQueue, 0);
                m_qWCacheLength[i][j][k].resize(nQueue, 0);

                /// Queue Sram Initialize
                m_qSramWriteBytes[i][j][k].resize(nQueue, 0);
                m_qSramReadBytes[i][j][k].resize(nQueue, 0);
                m_qSramLength[i][j][k].resize(nQueue, 0);

                /// Queue Hbm Initialize
                m_qHbmWriteBytes[i][j][k].resize(nQueue, 0);
                m_qHbmReadBytes[i][j][k].resize(nQueue, 0);
                m_qHbmLength[i][j][k].resize(nQueue, 0);
            }
        }

        // Sq Throughput, we donot log the Sq num.
        m_sqSendBytes[i].resize(nPorts);
        for (uint32_t j = 0; j < nPorts; j++)
        {
            m_sqSendBytes[i][j].resize(20, 0);
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++) 
    {
        Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
        for (uint64_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<PointToPointReorderNetDevice> netdev = 
                m_leafDevices[i].Get(j)->GetObject<PointToPointReorderNetDevice>();
            netdev->SetMmu(mmu);
            netdev->NotifyLinkUp();
            Ptr<NetDeviceQueueInterface> ndqi = netdev->GetObject<NetDeviceQueueInterface>();
            ndqi->SetMmu(mmu);
        }

        uint32_t id = i + GetSpineCount();
        uint32_t nPorts = mmu->GetNPorts();
        uint32_t nPriority = mmu->GetNPriorities();
        uint32_t nQueue = mmu->GetNQueues();

        m_portSendBytes[id].resize(nPorts, 0);
        m_queueSendBytes[id].resize(nPorts);

        /// Queue WCache Initialize
        m_qWCacheReadBytes[id].resize(nPorts);
        m_qWCacheWriteBytes[id].resize(nPorts);
        m_qWCacheLength[id].resize(nPorts);

        /// Queue Sram Initialize
        m_qSramWriteBytes[id].resize(nPorts);
        m_qSramReadBytes[id].resize(nPorts);
        m_qSramLength[id].resize(nPorts);

        /// Queue Hbm Initialize
        m_qHbmWriteBytes[id].resize(nPorts);
        m_qHbmReadBytes[id].resize(nPorts);
        m_qHbmLength[id].resize(nPorts);
        for (uint32_t j = 0; j < nPorts; j++)
        {
            m_queueSendBytes[id][j].resize(nPriority);
            m_qWCacheReadBytes[id][j].resize(nPriority);
            m_qWCacheWriteBytes[id][j].resize(nPriority);
            m_qWCacheLength[id][j].resize(nPriority);
            /// Queue Sram Initialize
            m_qSramWriteBytes[id][j].resize(nPriority);
            m_qSramReadBytes[id][j].resize(nPriority);
            m_qSramLength[id][j].resize(nPriority);

            /// Queue Hbm Initialize
            m_qHbmWriteBytes[id][j].resize(nPriority);
            m_qHbmReadBytes[id][j].resize(nPriority);
            m_qHbmLength[id][j].resize(nPriority);
            for (uint32_t k = 0; k < nPriority; k++)
            {
                m_queueSendBytes[id][j][k].resize(nQueue, 0);
                m_qWCacheReadBytes[id][j][k].resize(nQueue, 0);
                m_qWCacheWriteBytes[id][j][k].resize(nQueue, 0);
                m_qWCacheLength[id][j][k].resize(nQueue, 0);

                /// Queue Sram Initialize
                m_qSramWriteBytes[id][j][k].resize(nQueue, 0);
                m_qSramReadBytes[id][j][k].resize(nQueue, 0);
                m_qSramLength[id][j][k].resize(nQueue, 0);

                /// Queue Hbm Initialize
                m_qHbmWriteBytes[id][j][k].resize(nQueue, 0);
                m_qHbmReadBytes[id][j][k].resize(nQueue, 0);
                m_qHbmLength[id][j][k].resize(nQueue, 0);
            }
        }

        // Sq Throughput, we donot log the Sq num.
        m_sqSendBytes[id].resize(nPorts);
        for (uint32_t j = 0; j < nPorts; j++)
        {
            m_sqSendBytes[id][j].resize(20, 0);
        }
    }    
}

void
LeafSpineSimHelper::ConfigNormalCDFTraffic(double load, std::string flowSizeCdfFile, Time duration) 
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);
    
    m_normalLoad = load;
    m_flowSizeNormalCdfFile = flowSizeCdfFile;
    m_normalTrafficDuration = duration;

    if (!m_normalFlowSizeCdf.LoadCdf(m_flowSizeNormalCdfFile))
    {
        NS_FATAL_ERROR("Error when loading CDF file");
        return;
    }
    
    m_rvNormalFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvNormalFlowSizeCdf = m_normalFlowSizeCdf.CreateEmpiricalRv();
    m_rvNormalFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_normalFlowSizeCdf, m_normalLoad)));
}

void
LeafSpineSimHelper::ConfigBurstCDFTraffic(double load, std::string flowSizeCdfFile, Time duration, uint32_t burstSenders)
{
    NS_LOG_FUNCTION(this << load << flowSizeCdfFile);
    NS_ASSERT(load >= 0 && load <= 1);

    if ((load + m_normalLoad) > 1) {
        NS_FATAL_ERROR("The load sum should not be bigger than 1.");
    }

    m_burstLoad = load / burstSenders;
    m_flowSizeBurstCdfFile = flowSizeCdfFile;
    m_burstTrafficDuration = duration;
    m_cdfBurstSender = burstSenders;

    if (!m_burstFlowSizeCdf.LoadCdf(m_flowSizeNormalCdfFile))
    {
        NS_FATAL_ERROR("ERROR when loading CDF file");
        return;
    }

    m_rvBurstFlowInterval = CreateObject<ExponentialRandomVariable>();
    m_rvBurstFlowSizeCdf = m_burstFlowSizeCdf.CreateEmpiricalRv();
    m_rvBurstFlowInterval->SetAttribute("Mean", DoubleValue(1.0 / GetFlowArrivalRate(m_burstFlowSizeCdf, m_burstLoad)));
}

void
LeafSpineSimHelper::ConfigTraffic()
{
    NS_LOG_FUNCTION(this);
    ConfigNormalCDFTraffic(0.6, "examples/hybrid-buffer/flowsize-cdfs/ms_search.csv", MilliSeconds(50));
    ConfigBurstCDFTraffic(0.3, "examples/hybrid-buffer/flowsize-cdfs/fb_hadoop.csv", MilliSeconds(50), 3);
}

void
LeafSpineSimHelper::CreateNormalTraffic()
{
    NS_LOG_FUNCTION(this);
    uint16_t baseListenPort = 1000;
    if (m_flows.size() == 0) // Set up default flow when no flow is added
    {
        return;
    }

    for (auto& flow : m_flows)
    {
        NS_LOG_LOGIC(flow);
        uint16_t listenPort = baseListenPort + m_servers.Get(flow.dstId)->GetNApplications();
        Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), listenPort));
        ApplicationContainer sinkApp;

        AddressValue recvAddress(
            InetSocketAddress(m_serverInterfaces[flow.dstId].GetAddress(0), listenPort));
        ApplicationContainer sourceApp;
        if (m_socketType == "tcp")
        {
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_servers.Get(flow.dstId));
            uint32_t payload = flow.pktSize ? flow.pktSize : TCPPAYLOAD_BYTES;

            BulkSendHelper tcpSendHelper("ns3::TcpSocketFactory", Address());
            tcpSendHelper.SetAttribute("Remote", recvAddress);
            tcpSendHelper.SetAttribute("SendSize", UintegerValue(payload));
            tcpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            sourceApp = tcpSendHelper.Install(m_servers.Get(flow.srcId));
        }
        else
        {
            PacketSinkHelper sinkHelper("ns3::UdpSocketFactory", sinkLocalAddress);
            sinkApp = sinkHelper.Install(m_servers.Get(flow.dstId));
            int32_t payload = flow.pktSize ? flow.pktSize : UDPPAYLOAD_BYTES;

            OnOffHelper udpSendHelper("ns3::UdpSocketFactory", Address());
            udpSendHelper.SetAttribute("Remote", recvAddress);
            udpSendHelper.SetAttribute("MaxBytes", UintegerValue(flow.size));
            udpSendHelper.SetConstantRate(ConvertPhyRateToAppRate(flow.rate), payload);
            udpSendHelper.SetAttribute("OnTime", StringValue(flow.onTime));
            udpSendHelper.SetAttribute("OffTime", StringValue(flow.offTime));
            sourceApp = udpSendHelper.Install(m_servers.Get(flow.srcId));
        }

        sinkApp.Start(flow.startTime);
        sinkApp.Stop(flow.stopTime);
        sourceApp.Start(flow.startTime);
        sourceApp.Stop(flow.stopTime);
        m_sinkApps.push_back(sinkApp);
        m_sourceApps.push_back(sourceApp);
    }
}

void
LeafSpineSimHelper::CreateNormalCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvNormalFlowInterval == nullptr || m_rvNormalFlowSizeCdf == nullptr || m_normalLoad ==0)
    {
        NS_FATAL_ERROR("Normal Flow interval and CDF random variables are not created yet");
    }

    std::cout << "Generate Normal CDF flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_normalTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < GetServerCount(); dstId++) 
    {      
        uint32_t port = 5000;
        Time timeFlowStart = Seconds(m_rvNormalFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            uint32_t flowSize = m_rvNormalFlowSizeCdf->GetInteger();
            totalFlowSize += flowSize;
            do
            {
                srcId = rand() % GetServerCount();
            } 
            while (srcId == dstId);
           
            std::cout << "server " << srcId << " send to server " << dstId << 
            " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";
 
            InetSocketAddress remoteAddress(m_serverInterfaces[dstId].GetAddress(0), port);
            BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
            sendHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
            sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
            sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
            sendHelper.Install(m_servers.Get(srcId));
            
            PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                        InetSocketAddress(Ipv4Address::GetAny(), port));
            recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
            recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
            recvHelper.Install(m_servers.Get(dstId));
    
            timeFlowStart += Seconds(m_rvNormalFlowInterval->GetValue());
            port++;
            nFlows++;
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}

void
LeafSpineSimHelper::CreateBurstCDFTraffic()
{
    NS_LOG_FUNCTION(this);

    if (m_rvBurstFlowSizeCdf == nullptr || m_rvBurstFlowInterval == nullptr || m_burstLoad == 0)
    {
        NS_FATAL_ERROR("Burst interval and CDF random variables are not created yet");
        return;
    }

    if (m_cdfBurstSender > GetServerCount())
    {
        std::cout << "The burst sender is not legal, we set it to be m_nServers." << std::endl; 
        m_cdfBurstSender = GetServerCount();
    }

    std::cout << "Generate Burst CDF flows." << std::endl;
    uint32_t srcId = 0;
    uint32_t dstId = 0;
    uint64_t totalFlowSize = 0;
    uint32_t nFlows = 0;
    Time timeFlowLaunchEnd = m_startTime + m_burstTrafficDuration;
    
    std::cout << "flow launch end at " << timeFlowLaunchEnd << std::endl;

    for (; dstId < GetServerCount(); dstId++) 
    {      
        uint32_t port = 15000;
        Time timeFlowStart = Seconds(m_rvBurstFlowInterval->GetValue());
        while (timeFlowStart < timeFlowLaunchEnd) 
        {
            std::vector<uint32_t> burstSenders(GetServerCount(), 0);
            for (uint32_t i = 0; i < m_cdfBurstSender; i++) 
            {
                uint32_t flowSize = m_rvBurstFlowSizeCdf->GetInteger();
                totalFlowSize += flowSize;
                do
                {
                    srcId = rand() % GetServerCount();
                } 
                while (srcId == dstId || burstSenders[srcId] == 1);
           
                burstSenders[srcId] = 1;                

                std::cout << "server " << srcId << " send to server " << dstId << 
                " with size " << flowSize << " B, start at time " << timeFlowStart << "s.\n";
 
                InetSocketAddress remoteAddress(m_serverInterfaces[dstId].GetAddress(0), port);
                BulkSendHelper sendHelper("ns3::TcpSocketFactory", remoteAddress);
                sendHelper.SetAttribute("SendSize", UintegerValue(TCPPAYLOAD_BYTES));
                sendHelper.SetAttribute("MaxBytes", UintegerValue(flowSize));
                sendHelper.SetAttribute("StartTime", TimeValue(timeFlowStart));
                sendHelper.Install(m_servers.Get(srcId));
            
                PacketSinkHelper recvHelper("ns3::TcpSocketFactory",
                                            InetSocketAddress(Ipv4Address::GetAny(), port));
                recvHelper.SetAttribute("StartTime", TimeValue(Seconds(0)));
                recvHelper.SetAttribute("StopTime", TimeValue(m_stopTime));
                recvHelper.Install(m_servers.Get(dstId));
    
                port++;
                nFlows++;
            }
            timeFlowStart += Seconds(m_rvBurstFlowInterval->GetValue());
        }
    }

    std::cout << "Generate " << nFlows << " flows with an average size of "
              << 1.0 * totalFlowSize / nFlows << "B = " << 1.0 * totalFlowSize / nFlows / 1024
              << "KB = " << 1.0 * totalFlowSize / nFlows / 1024 / 1024 << "MB" << std::endl;
}


void 
LeafSpineSimHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);

    CreateNormalTraffic();
    CreateNormalCDFTraffic();
    CreateBurstCDFTraffic();
}

void
LeafSpineSimHelper::SetupRouterPacketFilterCS7()
{
    NS_LOG_FUNCTION(this);
    
    for (uint32_t i = 0; i < GetSpineCount(); i++) {
        Ptr<TrafficControlLayer> tc = m_spines.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each port(a.k.a # of leaf switches)
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_spineDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            rootFilter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootQdisc->AddPacketFilter(rootFilter);

            for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
            {
                // layer 2 classify rule: all flows go to queue 0
                Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
                Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
                Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
                l2Filter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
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
            }
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        Ptr<TrafficControlLayer> tc = m_leaves.Get(i)->GetObject<TrafficControlLayer>();
        // Install packet filters for each port(a.k.a devices include spine and server)
        // First ServerPerLeaf devices are connected to servers
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_leafDevices[i].Get(j));
            // root classify rule: All flows goto hp
            Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
            rootFilter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetAny(),
                                        Ipv4Address::GetAny(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        0,
                                        0xffff,
                                        0);
            rootQdisc->AddPacketFilter(rootFilter);

            for (uint32_t l2id = 0; l2id < rootQdisc->GetNQueueDiscClasses(); l2id++)
            {
                // layer 2 classify rule: all flows go to queue 0
                Ptr<QueueDiscClass> l2Cls = rootQdisc->GetQueueDiscClass(l2id);
                Ptr<QueueDisc> l2Qdisc = l2Cls->GetQueueDisc();
                Ptr<FiveTuplePacketFilter> l2Filter = CreateObject<FiveTuplePacketFilter>();
                l2Filter->AddClassifyRule(TcpL4Protocol::PROT_NUMBER,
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
            }
        }
    }
}

void
LeafSpineSimHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);
    SetupRouterPacketFilterCS7();
}

void
LeafSpineSimHelper::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);

    TrafficControlHelper tcHelper;
    
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 1500 << 10)));

    for (uint32_t i = 0; i < GetServerCount(); i++)
    {
        NS_LOG_LOGIC("Install traffic control on host" << i);
        Ptr<NetDevice> dev = m_serverDevices[i].Get(0);
        Ptr<TrafficControlLayer> tc = m_servers.Get(i)->GetObject<TrafficControlLayer>();
        tc->DeleteRootQueueDiscOnDevice(dev);

        tcHelper.Install(dev);
    }
}

void
LeafSpineSimHelper::SetupRouterQueueDisc()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {
        Ptr<Node> node = m_spines.Get(i);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            Ptr<NetDevice> dev = m_spineDevices[i].Get(j);
            tc->DeleteRootQueueDiscOnDevice(dev);
        }
    }

    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
        Ptr<Node> node = m_leaves.Get(i);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            Ptr<NetDevice> dev = m_leafDevices[i].Get(j);
            tc->DeleteRootQueueDiscOnDevice(dev);
        }
    }
    
    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    
    for (uint32_t i = 0; i < GetSpineCount(); i++)
    {     
        QueueDiscContainer rootQdiscs = tcHelper.Install(m_spineDevices[i]);

        // Install qdiscs for each output port
        for (uint32_t j = 0; j < m_spineDevices[i].GetN(); j++)
        {
            // layer 1: sp scheduler
            Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(j)->GetObject<PrioQueueDisc>();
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
                // layer 2 (lp): sp scheduler
                Ptr<PrioQueueDisc> lpQdisc = CreateObject<PrioQueueDisc>();
                lpQdisc->SetLayerId(QueueDisc::queue);
                Ptr<QueueDiscClass> lpCls = CreateObject<QueueDiscClass>();
                lpCls->SetQueueDisc(lpQdisc);
                rootQdisc->AddQueueDiscClass(lpCls);

                {
                    // layer 3 (cs3-cs7): 5 fifo queues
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

    for (uint32_t i = 0; i < GetLeafCount(); i++)
    {
         QueueDiscContainer rootQdiscs = tcHelper.Install(m_leafDevices[i]);

        // Install qdiscs for each output port
        for (uint32_t j = 0; j < m_leafDevices[i].GetN(); j++)
        {
            // layer 1: sp scheduler
            Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(j)->GetObject<PrioQueueDisc>();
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
                // layer 2 (lp): sp scheduler
                Ptr<PrioQueueDisc> lpQdisc = CreateObject<PrioQueueDisc>();
                lpQdisc->SetLayerId(QueueDisc::queue);
                Ptr<QueueDiscClass> lpCls = CreateObject<QueueDiscClass>();
                lpCls->SetQueueDisc(lpQdisc);
                rootQdisc->AddQueueDiscClass(lpCls);

                {
                    // layer 3 (cs3-cs7): 5 fifo queues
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

void
LeafSpineSimHelper::TraceSocket()
{
    NS_LOG_FUNCTION(this);
    if (m_enablePortThroughputTracing)
    {
        for (uint32_t i = 0; i < GetSpineCount(); i++) 
        {
            for (uint32_t pid = 0; pid < m_spineDevices[i].GetN(); pid++)
            {
                AsciiTraceHelper ascii;
                std::stringstream traceFname;
                traceFname << "spine-" << i << "-port-throughput-" << m_simName << "-p" << pid << ".csv";
                Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                *stream->GetStream() << "start,end,sendRate" << std::endl;

                Ptr<NetDevice> dev = m_spineDevices[i].Get(pid);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TracePortTxComplete, &m_portSendBytes));

                Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                    &TracePortThroughput,
                                    stream,
                                    &m_portSendBytes[i][pid],
                                    m_portThroughputMeasureWindow);
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            for (uint32_t pid = 0; pid < m_leafDevices[i].GetN(); pid++)
            {
                AsciiTraceHelper ascii;
                std::stringstream traceFname;
                traceFname << "leaf-" << i << "-port-throughput-" << m_simName << "-p" << pid << ".csv";
                Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                *stream->GetStream() << "start,end,sendRate" << std::endl;

                Ptr<NetDevice> dev = m_leafDevices[i].Get(pid);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TracePortTxComplete, &m_portSendBytes));

                Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                    &TracePortThroughput,
                                    stream,
                                    &m_portSendBytes[i + GetSpineCount()][pid],
                                    m_portThroughputMeasureWindow);
            }
        }
    }

    if (m_enableQueueThroughputTracing)
    {
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            for (uint32_t port = 0; port < m_spineDevices[i].GetN(); port++)
            {
                Ptr<NetDevice> dev = m_spineDevices[i].Get(port);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TraceQueueTxComplete, &m_queueSendBytes));

                for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                {
                    for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                    {
                        AsciiTraceHelper ascii;
                        std::stringstream traceFname;
                        traceFname << "spine-"  << i << "-queue-throughput-" << m_simName << "-p" << port << "-pri" << pri
                               << "-q" << qId << ".csv";
                        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                        *stream->GetStream() << "start,end,sendRate" << std::endl;

                        Simulator::Schedule(m_startTime + m_queueThroughputMeasureWindow,
                                            &TraceQueueThroughput,
                                            stream,
                                            &m_queueSendBytes[i][port][pri][qId],
                                            m_queueThroughputMeasureWindow);
                    }
                }
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            for (uint32_t port = 0; port < m_leafDevices[i].GetN(); port++)
            {
                Ptr<NetDevice> dev = m_leafDevices[i].Get(port);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TraceQueueTxComplete, &m_queueSendBytes));

                for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                {
                    for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                    {
                        AsciiTraceHelper ascii;
                        std::stringstream traceFname;
                        traceFname << "leaf-"  << i << "-queue-throughput-" << m_simName << "-p" << port << "-pri" << pri
                               << "-q" << qId << ".csv";
                        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                        *stream->GetStream() << "start,end,sendRate" << std::endl;

                        Simulator::Schedule(m_startTime + m_queueThroughputMeasureWindow,
                                            &TraceQueueThroughput,
                                            stream,
                                            &m_queueSendBytes[i + GetSpineCount()][port][pri][qId],
                                            m_queueThroughputMeasureWindow);
                    }
                }
            }
        }

    }

    if (m_enableSqThroughputTracing)
    {
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            for (uint32_t port = 0; port < m_spineDevices[i].GetN(); port++)
            {
                Ptr<NetDevice> dev = m_spineDevices[i].Get(port);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TraceSqTxComplete, &m_sqSendBytes));

                for (uint32_t sq = 0; sq < 20; sq++)
                {
                    AsciiTraceHelper ascii;
                    std::stringstream traceFname;
                    traceFname << "spine-" << i << "-sq-throughput-" << m_simName << "-p" << port << "-sq" << sq << ".csv";    
                    Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                    *stream->GetStream() << "start,end,sendRate" << std::endl;

                    Simulator::Schedule(m_startTime + m_sqThroughputMeasureWindow,
                                        &TraceSqThroughput,
                                        stream,
                                        &m_sqSendBytes[i][port][sq],
                                        m_sqThroughputMeasureWindow);
                }
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            for (uint32_t port = 0; port < m_leafDevices[i].GetN(); port++)
            {
                Ptr<NetDevice> dev = m_leafDevices[i].Get(port);
                Ptr<PointToPointReorderNetDevice> reorder =
                    StaticCast<PointToPointReorderNetDevice>(dev);
                reorder->TraceConnectWithoutContext(
                    "ReorderPhyTxEnd",
                    MakeBoundCallback(&TraceSqTxComplete, &m_sqSendBytes));

                for (uint32_t sq = 0; sq < 20; sq++)
                {
                    AsciiTraceHelper ascii;
                    std::stringstream traceFname;
                    traceFname << "leaf-" << i << "-sq-throughput-" << m_simName << "-p" << port << "-sq" << sq << ".csv";    
                    Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                    *stream->GetStream() << "start,end,sendRate" << std::endl;

                    Simulator::Schedule(m_startTime + m_sqThroughputMeasureWindow,
                                        &TraceSqThroughput,
                                        stream,
                                        &m_sqSendBytes[i][port][sq],
                                        m_sqThroughputMeasureWindow);
                }
            }
        }
    }
}

void
LeafSpineSimHelper::TraceMmu()
{
    NS_LOG_FUNCTION(this);

    if (m_enableBufferUsageTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-"  << i << "-buffer-usage-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,sram,wcache,dram" << std::endl;
            streams.push_back(stream);
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-"  << i << "-buffer-usage-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,sram,wcache,dram" << std::endl;
            streams.push_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "Store",
                MakeBoundCallback(&TraceBufferUsage, streams, PacketWrite));
            mmu->TraceConnectWithoutContext(
                "Fetch",
                MakeBoundCallback(&TraceBufferUsage, streams, PacketRead));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "Store",
                MakeBoundCallback(&TraceBufferUsage, streams, PacketWrite));
            mmu->TraceConnectWithoutContext(
                "Fetch",
                MakeBoundCallback(&TraceBufferUsage, streams, PacketRead));
        }
    }

    if (m_enableQueueUsageTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-" << i << "-queue-usage-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,port,pri,queue,size" << std::endl;
            streams.push_back(stream); 
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-" << i << "-queue-usage-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,port,pri,queue,size" << std::endl;
            streams.push_back(stream);
        }        

        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "Store",
                MakeBoundCallback(&TraceQueueUsage, streams));
            mmu->TraceConnectWithoutContext(
                "Fetch",
                MakeBoundCallback(&TraceQueueUsage, streams));
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "Store",
                MakeBoundCallback(&TraceQueueUsage, streams));
            mmu->TraceConnectWithoutContext(
                "Fetch",
                MakeBoundCallback(&TraceQueueUsage, streams));
        }
    }

    if (m_enableBmResultTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-" << i << "-bm-result-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,port,sq,priority,qIndex,result,qTotalRcvd,qMaxUsed,qUsed" << std::endl;
            streams.push_back(stream);
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++) 
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-" << i << "-bm-result-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "time,port,sq,priority,qIndex,result,qTotalRcvd,qMaxUsed,qUsed" << std::endl;
            streams.push_back(stream);
        }

        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext("CheckAdmission",
                                            MakeBoundCallback(&TraceMmuDecision, streams));
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext("CheckAdmission",
                                            MakeBoundCallback(&TraceMmuDecision, streams));
        }
    }   
}

void
LeafSpineSimHelper::TraceOffChipBuffer()
{
    NS_LOG_FUNCTION(this);

    if (m_enableSramThroughputTracing) {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-" << i << "-sram-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;

            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "SramReadComplete",
                MakeBoundCallback(&TraceSramRwComplete, &m_sramReadBytes, &m_qSramReadBytes, PacketRead));
            mmu->TraceConnectWithoutContext(
                "SramWriteComplete",
                MakeBoundCallback(&TraceSramRwComplete, &m_sramWriteBytes, &m_qSramWriteBytes, PacketWrite));
            Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_sramReadBytes[i],
                                &m_sramWriteBytes[i],
                                0,
                                0,
                                m_sramThroughputMeasureWindow);

            if (m_enableQueueSramTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "spine-" << i << "-queue-sram-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,sram" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_spineDevices[i].GetN(); port++)
                {
                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "spine-" << i << "-queue-sram-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "spine-" << i << "-queue-sram-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
                                                &TraceQueueBufferThroughput,
                                                streamth_read,
                                                &m_qSramReadBytes[i][port][pri][qId],
                                                0,
                                                pri,
                                                qId,
                                                m_queueSramMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
                                                &TraceQueueBufferThroughput,
                                                streamth_write,
                                                &m_qSramWriteBytes[i][port][pri][qId],
                                                0,
                                                pri,
                                                qId,
                                                m_queueSramMeasureWindow);
                        }
                    }
                }
            }
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-" << i << "-sram-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;

            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            mmu->TraceConnectWithoutContext(
                "SramReadComplete",
                MakeBoundCallback(&TraceSramRwComplete, &m_sramReadBytes, &m_qSramReadBytes, PacketRead));
            mmu->TraceConnectWithoutContext(
                "SramWriteComplete",
                MakeBoundCallback(&TraceSramRwComplete, &m_sramWriteBytes, &m_qSramWriteBytes, PacketWrite));
            Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_sramReadBytes[i + GetSpineCount()],
                                &m_sramWriteBytes[i + GetSpineCount()],
                                0,
                                0,
                                m_sramThroughputMeasureWindow);

            if (m_enableQueueSramTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "leaf-" << i << "-queue-sram-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,sram" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_leafDevices[i].GetN(); port++)
                {
                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "leaf-" << i << "-queue-sram-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "leaf-" << i << "-queue-sram-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
                                                &TraceQueueBufferThroughput,
                                                streamth_read,
                                                &m_qSramReadBytes[i + GetSpineCount()][port][pri][qId],
                                                0,
                                                pri,
                                                qId,
                                                m_queueSramMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
                                                &TraceQueueBufferThroughput,
                                                streamth_write,
                                                &m_qSramWriteBytes[i + GetSpineCount()][port][pri][qId],
                                                0,
                                                pri,
                                                qId,
                                                m_queueSramMeasureWindow);
                        }
                    }
                }
            }
        }

        if (m_enableQueueSramTracing) 
        {
            for (uint32_t i = 0; i < GetSpineCount(); i++)
            {
                Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
                mmu->TraceConnectWithoutContext(
                        "SramReadComplete",
                        MakeBoundCallback(&TraceSramBufferUsage, streams, &m_qSramLength, PacketRead));
                mmu->TraceConnectWithoutContext(
                        "SramWriteComplete",
                        MakeBoundCallback(&TraceSramBufferUsage, streams, &m_qSramLength, PacketWrite));
            }

            for (uint32_t i = 0; i < GetLeafCount(); i++)
            {
                Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
                mmu->TraceConnectWithoutContext(
                        "SramReadComplete",
                        MakeBoundCallback(&TraceSramBufferUsage, streams, &m_qSramLength, PacketRead));
                mmu->TraceConnectWithoutContext(
                        "SramWriteComplete",
                        MakeBoundCallback(&TraceSramBufferUsage, streams, &m_qSramLength, PacketWrite));
            }
        }
    }

    // Note: for Wcache The Write throughput is the Bandwidth 
    // from Outside writing into WCache. But for Read Bandwidth,
    // it only to log the Port Wcache read Bandwidth, to compare
    // the read bandwidth.
    if (m_enableWCacheThroughputTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-" << i << "-wcache-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,send_rate" << std::endl;

            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
            Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
            Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
            
            contiguous->TraceConnectWithoutContext(
                "WCacheReadComplete",
                MakeBoundCallback(&TraceWCacheRwComplete, &m_wcacheReadBytes, &m_qWCacheReadBytes, PacketRead));
            offChipBuffer->TraceConnectWithoutContext(
                "WCacheWriteComplete",
                MakeBoundCallback(&TraceWCacheRwComplete, &m_wcacheWriteBytes, &m_qWCacheWriteBytes, PacketWrite));
            Simulator::Schedule(m_startTime + m_wcacheThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_wcacheReadBytes[i],
                                &m_wcacheWriteBytes[i],
                                0,
                                0,
                                m_wcacheThroughputMeasureWindow);

            // Queue WCache Throughput and Usage Log.
            if (m_enableQueueWCacheTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "spine-" << i << "-queue-wcache-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,wcache" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_spineDevices[i].GetN(); port++)
                {
                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "spine-" << i << "-queue-wcache-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "spine-" << i << "-queue-wcache-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_read,
                                            &m_qWCacheReadBytes[i][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueWCacheMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_write,
                                            &m_qWCacheWriteBytes[i][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueWCacheMeasureWindow);
                        }
                    }
                }
            }
        }

        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-" << i << "-wcache-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,send_rate" << std::endl;

            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
            Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
            Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
            
            contiguous->TraceConnectWithoutContext(
                "WCacheReadComplete",
                MakeBoundCallback(&TraceWCacheRwComplete, &m_wcacheReadBytes, &m_qWCacheReadBytes, PacketRead));
            offChipBuffer->TraceConnectWithoutContext(
                "WCacheWriteComplete",
                MakeBoundCallback(&TraceWCacheRwComplete, &m_wcacheWriteBytes, &m_qWCacheWriteBytes, PacketWrite));
            Simulator::Schedule(m_startTime + m_wcacheThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_wcacheReadBytes[i + GetSpineCount()],
                                &m_wcacheWriteBytes[i + GetSpineCount()],
                                0,
                                0,
                                m_wcacheThroughputMeasureWindow);

            // Queue WCache Throughput and Usage Log.
            if (m_enableQueueWCacheTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "leaf-" << i << "-queue-wcache-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,wcache" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_leafDevices[i].GetN(); port++)
                {
                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "leaf-" << i << "-queue-wcache-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Queue Sram Throughput and Usage Log.
                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "leaf-" << i << "-queue-wcache-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_read,
                                            &m_qWCacheReadBytes[i + GetSpineCount()][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueWCacheMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_write,
                                            &m_qWCacheWriteBytes[i + GetSpineCount()][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueWCacheMeasureWindow);
                        }
                    }
                }
            }
        }
        
        if (m_enableQueueWCacheTracing)
        {
            for (uint32_t i = 0; i < GetSpineCount(); i++)
            {      
                Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
                Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
                Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
                Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
  
                contiguous->TraceConnectWithoutContext(
                        "WCacheReadComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketRead));
                offChipBuffer->TraceConnectWithoutContext(
                        "WCacheWriteComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketWrite));
                contiguous->TraceConnectWithoutContext(
                        "DramWriteComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketReadWCache));
 
            }

            for (uint32_t i = 0; i < GetLeafCount(); i++)
            {   
                Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
                Ptr<OffChipBuffer> offChipBuffer = mmu->GetOffChipBuffer();
                Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
                Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
                contiguous->TraceConnectWithoutContext(
                        "WCacheReadComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketRead));
                offChipBuffer->TraceConnectWithoutContext(
                        "WCacheWriteComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketWrite));
                contiguous->TraceConnectWithoutContext(
                        "DramWriteComplete",
                        MakeBoundCallback(&TraceWCacheBufferUsage, streams, &m_qWCacheLength, PacketReadWCache));
 
            }
        }
    }

    if (m_enableHbmThroughputTracing)
    {
        std::vector<Ptr<OutputStreamWrapper>> streams;
        for (uint32_t i = 0; i < GetSpineCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "spine-" << i << "-hbm-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;
        
            Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
            Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
            Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
            
            contiguous->TraceConnectWithoutContext(
                "DramReadComplete",
                MakeBoundCallback(&TraceOffChipBufferRwComplete, &m_hbmReadBytes, &m_qHbmReadBytes, PacketRead));
            contiguous->TraceConnectWithoutContext(
                "DramWriteComplete",
                MakeBoundCallback(&TraceOffChipBufferRwComplete, &m_hbmWriteBytes, &m_qHbmWriteBytes, PacketWrite));
            
            Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_hbmReadBytes[i],
                                &m_hbmWriteBytes[i],
                                0,
                                0,
                                m_hbmThroughputMeasureWindow);

            // Queue Hbm Throughput and Usage Log.
            if (m_enableQueueHbmTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "spine-" << i << "-queue-hbm-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,hbm actual used,hbm allocated,utilization" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_spineDevices[i].GetN(); port++)
                {
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "spine-" << i << "-queue-hbm-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "spine-" << i << "-queue-hbm-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_read,
                                            &m_qHbmReadBytes[i][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueHbmMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_write,
                                            &m_qHbmWriteBytes[i][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueHbmMeasureWindow);
                        }
                    }
                }
            }
        }
        
        for (uint32_t i = 0; i < GetLeafCount(); i++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "leaf-" << i << "-hbm-throughput-" << m_simName << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;
        
            Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
            Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
            Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);
            
            contiguous->TraceConnectWithoutContext(
                "DramReadComplete",
                MakeBoundCallback(&TraceOffChipBufferRwComplete, &m_hbmReadBytes, &m_qHbmReadBytes, PacketRead));
            contiguous->TraceConnectWithoutContext(
                "DramWriteComplete",
                MakeBoundCallback(&TraceOffChipBufferRwComplete, &m_hbmWriteBytes, &m_qHbmWriteBytes, PacketWrite));
            
            Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                                &TraceThroughput,
                                stream,
                                &m_hbmReadBytes[i + GetSpineCount()],
                                &m_hbmWriteBytes[i + GetSpineCount()],
                                0,
                                0,
                                m_hbmThroughputMeasureWindow);

            // Queue Sram Throughput and Usage Log.
            if (m_enableQueueHbmTracing)
            {
                // Usage
                AsciiTraceHelper ascii_usage;
                std::stringstream traceFname_usage;
                traceFname_usage << "leaf-" << i << "-queue-hbm-usage-" << m_simName << ".csv";
                Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
                *stream_usage->GetStream() << "time,port,pri,queue,hbm actual used,hbm allocated,utilization" << std::endl;
                streams.push_back(stream_usage);
                for (uint32_t port = 0; port < m_leafDevices[i].GetN(); port++)
                {
                    // Throughput
                    AsciiTraceHelper ascii_th_read;
                    std::stringstream traceFnameth_read;
                    traceFnameth_read << "leaf-" << i << "-queue-hbm-read-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
                    *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

                    // Throughput
                    AsciiTraceHelper ascii_th_write;
                    std::stringstream traceFnameth_write;
                    traceFnameth_write << "leaf-" << i << "-queue-hbm-write-throughput-" << m_simName << "-p" << port << ".csv";
                    Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
                    *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
                    for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
                    {
                        for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
                        {
                            Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_read,
                                            &m_qHbmReadBytes[i + GetSpineCount()][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueHbmMeasureWindow);

                            Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
                                            &TraceQueueBufferThroughput,
                                            streamth_write,
                                            &m_qHbmWriteBytes[i + GetSpineCount()][port][pri][qId],
                                            0,
                                            pri,
                                            qId,
                                            m_queueHbmMeasureWindow);
                        }
                    }
                }
            }
        }
        
        if (m_enableQueueHbmTracing)
        {
            for (uint32_t i = 0; i < GetSpineCount(); i++)
            {
                Ptr<SwitchMmu> mmu = m_spines.Get(i)->GetObject<SwitchMmu>();
                Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
                Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);

                contiguous->TraceConnectWithoutContext(
                        "DramReadComplete",
                        MakeBoundCallback(&TraceHbmBufferUsage, streams, &m_qHbmLength, PacketRead));
                contiguous->TraceConnectWithoutContext(
                        "DramWriteComplete",
                        MakeBoundCallback(&TraceHbmBufferUsage, streams, &m_qHbmLength, PacketWrite));
            }

            for (uint32_t i = 0; i < GetLeafCount(); i++)
            {
                Ptr<SwitchMmu> mmu = m_leaves.Get(i)->GetObject<SwitchMmu>();
                Ptr<BufferPool> bufferPool = mmu->GetBufferPool();
                Ptr<ContiguousBufferPool> contiguous = StaticCast<ContiguousBufferPool>(bufferPool);

                contiguous->TraceConnectWithoutContext(
                        "DramReadComplete",
                        MakeBoundCallback(&TraceHbmBufferUsage, streams, &m_qHbmLength, PacketRead));
                contiguous->TraceConnectWithoutContext(
                        "DramWriteComplete",
                        MakeBoundCallback(&TraceHbmBufferUsage, streams, &m_qHbmLength, PacketWrite));
            }
        }
    }
}


}//namespace hb

} // namespace ns3
