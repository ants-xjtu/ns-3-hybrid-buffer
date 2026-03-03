#include "star-sim-base.h"

#include "ns3/internet-stack-helper.h"
#include <cstdint>

namespace ns3
{

namespace hb
{

NS_LOG_COMPONENT_DEFINE("StarSimBase");

StarSimBase::StarSimBase(std::string simName, Time start, Time stop)
    : SimHelper(simName, start, stop)
{
    NS_LOG_FUNCTION(this << simName);

    m_simulatorFactory.SetTypeId("ns3::SwitchSimulatorImpl");

    m_routerQdiscFactory.SetTypeId("ns3::OutputQueueDisc");

    m_enableHbmThroughputTracing = false;
    m_enableWBufferThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enablePortThroughputTracing = false;

    m_enableSramBufferUsageTracing = false;
    m_enableWriteBufferUsageTracing = false;
    m_enableDramBufferUsageTracing = false;
    m_enableGlobalStatsTracing = false;
    m_enableVOQUsageTracing = false;
    m_enablePacketArrivalTracing = false;
    m_enablePacketReadLatencyTracing = false;
    m_enableDramSchedulerTracing = false;

    m_hbmReadBytes = 0;
    m_hbmWriteBytes = 0;
    m_sramWriteBytes = 0;
    m_sramReadBytes = 0;
    m_wbufferWriteBytes = 0;
    m_wbufferReadBytes = 0;
}

StarSimBase::~StarSimBase()
{
    NS_LOG_FUNCTION(this);
}

Time 
StarSimBase::GetRtt()
{
    NS_LOG_FUNCTION(this);
    return 4 * (m_linkDelay);
}

uint64_t 
StarSimBase::GetBdp()
{
    NS_LOG_FUNCTION(this);
    DataRate bottleLinkCapacity = std::min(m_routerRecvLinkCapacity, m_routerSendLinkCapacity);
    return static_cast<uint64_t>(bottleLinkCapacity * GetRtt() / 8);
}

void 
StarSimBase::EnableHbmThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableHbmThroughputTracing = true;
    m_hbmThroughputMeasureWindow = measureWindow;
}

void 
StarSimBase::EnableWBufferThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableWBufferThroughputTracing = true;
    m_wbufferThroughputMeasureWindow = measureWindow;
}

void 
StarSimBase::EnableSramThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableSramThroughputTracing = true;
    m_sramThroughputMeasureWindow = measureWindow;
}

void 
StarSimBase::EnableSramBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableSramBufferUsageTracing = true;
}

void 
StarSimBase::EnableDramBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableDramBufferUsageTracing = true;
}

void 
StarSimBase::EnableWriteBufferUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableWriteBufferUsageTracing = true;
}

void 
StarSimBase::EnableVOQUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableVOQUsageTracing = true;
}

void
StarSimBase::EnableGlobalStatsTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableGlobalStatsTracing = true;
}

void 
StarSimBase::EnablePortThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enablePortThroughputTracing = true;
    m_portThroughputMeasureWindow = measureWindow;
}

void
StarSimBase::EnablePacketReadLatencyTracing()
{
    NS_LOG_FUNCTION(this);
    m_enablePacketReadLatencyTracing = true;
}

void
StarSimBase::EnableAverageVOQUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableAverageVOQUsageTracing = true;
}

void
StarSimBase::EnablePacketArrivalTracing()
{
    NS_LOG_FUNCTION(this);
    m_enablePacketArrivalTracing = true;
}

void
StarSimBase::EnableDramSchedulerTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableDramSchedulerTracing = true;
}

Ptr<Node> 
StarSimBase::GetHostNode(uint32_t i) const
{
    NS_LOG_FUNCTION(this);
    return m_host.Get(i);
}

Ptr<NetDevice> 
StarSimBase::GetHostDevice(uint32_t i) const
{
    NS_LOG_FUNCTION(this);
    return m_hostDevices.Get(i);
}

void 
StarSimBase::SetRouterConfig(TrafficManager::RouterConfig& routerConfig)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig = routerConfig;
}

const TrafficManager::RouterConfig& 
StarSimBase::GetRouterConfig() const
{
    return m_routerConfig;
}

void 
StarSimBase::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.nPort = nPort;
}

uint32_t 
StarSimBase::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.nPort;
}

void 
StarSimBase::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.nPriority = nPriority;
}

uint32_t 
StarSimBase::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.nPriority;
}

void 
StarSimBase::SetSramBufferSize(uint64_t sramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.sramBufferSize = sramBufferSize;
}

uint64_t 
StarSimBase::GetSramBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.sramBufferSize;
}

void 
StarSimBase::SetSramBufferNum(uint64_t sramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.sramBufferNum = sramBufferNum;
}

uint64_t 
StarSimBase::GetSramBufferNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.sramBufferNum;
}

void 
StarSimBase::SetDramBufferSize(uint64_t dramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramBufferSize = dramBufferSize;
}

uint64_t 
StarSimBase::GetDramBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramBufferSize;
}

void 
StarSimBase::SetDramBufferNum(uint64_t dramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramBufferNum = dramBufferNum;
}

uint64_t 
StarSimBase::GetDramBufferNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramBufferNum;
}

void 
StarSimBase::SetWriteBufferSize(uint64_t writeBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.writeBufferSize = writeBufferSize;
}

uint64_t 
StarSimBase::GetWriteBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.writeBufferSize;
}

void 
StarSimBase::SetWriteBufferNum(uint64_t writeBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.writeBufferNum = writeBufferNum;
}

uint64_t 
StarSimBase::GetWriteBufferNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.writeBufferNum;
}

void 
StarSimBase::SetDramAtomicOpsize(uint32_t dramAtomicOpsize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramAtomicOpsize = dramAtomicOpsize;
}

uint32_t 
StarSimBase::GetDramAtomicOpsize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramAtomicOpsize;
}

void 
StarSimBase::SetNDramChannel(uint32_t nDramChannel)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramChannelNum = nDramChannel;
}

uint32_t 
StarSimBase::GetNDramChannel() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramChannelNum;
}

void 
StarSimBase::SetDramConfigPath(std::string& configPath)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramConfigPath = configPath;
}

const std::string& 
StarSimBase::GetDramConfigPath() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramConfigPath;
}

void 
StarSimBase::SetPrefetchBufferSize(QueueSize size)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.prefetchBufferSize = size;
}

QueueSize 
StarSimBase::GetPrefetchBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.prefetchBufferSize;
}

void 
StarSimBase::SetAdmissionPolicy(TrafficManager::AdmissionPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.admissionPolicy = policy;
}

TrafficManager::AdmissionPolicy 
StarSimBase::GetAdmissionPolicy() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.admissionPolicy;
}

void 
StarSimBase::SetEvictionPolicy(TrafficManager::EvictionPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.evictionPolicy = policy;
}

TrafficManager::EvictionPolicy 
StarSimBase::GetEvictionPolicy() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.evictionPolicy;
}

void
StarSimBase::SetQueueType(VirtualOutputQueueManager::QueueType type)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.queueType = type;
}

VirtualOutputQueueManager::QueueType
StarSimBase::GetQueueType() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.queueType;
}

void
StarSimBase::AddProtectedQueue(uint32_t port, uint32_t prio)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.m_protectedMap[{port, prio}] = true;
}

void
StarSimBase::ConfigTopology(uint32_t numSpokes, DataRate linkCapacity, Time linkDelay)
{
    NS_LOG_FUNCTION(this << numSpokes << linkCapacity << linkDelay);
    ConfigTopology(numSpokes, linkCapacity, linkCapacity, linkDelay);
}

void
StarSimBase::ConfigTopology(uint32_t nHost,
                              DataRate recvLinkCapacity,
                              DataRate sendLinkCapacity,
                              Time linkDelay)
{
    NS_LOG_FUNCTION(this << nHost << recvLinkCapacity << sendLinkCapacity << linkDelay);
    NS_ASSERT(nHost > 0);
    
    m_nHost = nHost;
    SetNPort(m_nHost);
    m_routerRecvLinkCapacity = recvLinkCapacity;
    m_routerSendLinkCapacity = sendLinkCapacity;
    m_linkDelay = linkDelay;
}

void
StarSimBase::CreateTopology()
{
    NS_LOG_FUNCTION(this);
    m_router = CreateObject<Node>();
    m_host.Create(m_nHost);

    NS_LOG_LOGIC("Install links");
    PointToPointHelper p2pHelper;
    p2pHelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p"))); // default 2 packets of tx queue
    p2pHelper.SetChannelAttribute("Delay", TimeValue(m_linkDelay));
    for (uint32_t port = 0; port < m_nHost; port++) {
        NetDeviceContainer nd = p2pHelper.Install(m_router, GetHostNode(port));
        Ptr<NetDevice> routerDevice = nd.Get(0);
        Ptr<NetDevice> hostDevice = nd.Get(1);

        routerDevice->SetAttribute("DataRate", DataRateValue(m_routerSendLinkCapacity));
        hostDevice->SetAttribute("DataRate", DataRateValue(m_routerRecvLinkCapacity));
        
        m_routerDevices.Add(routerDevice);
        m_hostDevices.Add(hostDevice);
    }

    NS_LOG_LOGIC("Install Internet stack");
    InternetStackHelper stackHelper;
    stackHelper.Install(m_router);
    stackHelper.Install(m_host);

    NS_LOG_LOGIC("Assign addresses");
    Ipv4AddressHelper addrHelper("10.1.1.0", "255.255.255.0");
    for (uint32_t i = 0; i < m_host.GetN(); ++i)
    {
        m_routerInterfaces.Add(addrHelper.Assign(m_routerDevices.Get(i)));
        m_hostInterfaces.Add(addrHelper.Assign(m_hostDevices.Get(i)));
        addrHelper.NewNetwork();
    }
}

void
StarSimBase::SetupSwitch()
{
    NS_LOG_FUNCTION(this);
    TrafficManagerHelper tmHelper(m_routerConfig);
    Ptr<TrafficManager> tm = tmHelper.Install(m_router);

    uint32_t nPort = tm->GetNPort();
    NS_ASSERT_MSG(nPort == m_nHost, "StarSimBase: router port num misbatch");
    
    m_portSendBytes.resize(nPort, 0);
    m_listenPorts.resize(nPort, 10001);
}

void
StarSimBase::SetupSimulator() 
{
    NS_LOG_FUNCTION(this);

    m_starSim = m_simulatorFactory.Create<SwitchSimulatorImpl>();

    Simulator::SetImplementation(m_starSim);
}

void
StarSimBase::AttachMemorySystem()
{
    NS_LOG_FUNCTION(this);
    
    Ptr<OffChipBuffer> offChipBuffer = m_router->GetObject<OffChipBuffer>();
    Ptr<MemorySystem> memorySystem = offChipBuffer->GetMemorySystem();

    NS_ASSERT_MSG(memorySystem, "StarSimBase::AttatchMemorySystem: cannot get memory system");

    m_starSim->SetMemorySystem(memorySystem);
}

void
StarSimBase::Finish()
{
    NS_LOG_FUNCTION(this);
    
    Ptr<OffChipBuffer> off_chip_buffer = m_router->GetObject<OffChipBuffer>();
    Ptr<MemorySystem> memorySystem = off_chip_buffer->GetMemorySystem();

    memorySystem->Finalize();
    SimHelper::Finish();
}

void
StarSimBase::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);
    TrafficControlHelper tcHelper;
    
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 1500 << 10)));

    for (uint32_t i = 0; i < m_nHost; i++)
    {
        NS_LOG_LOGIC("Install traffic control on host " << i);

        // Delete the existing root qdisc
        // The root queue qidsc was installed when assigning IP addresses
        Ptr<Node> node = m_host.Get(i);
        Ptr<NetDevice> dev = node->GetDevice(0);
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        tc->DeleteRootQueueDiscOnDevice(dev);

        tcHelper.Install(dev);
    }
}

void
StarSimBase::SetupRouterQueueDisc()
{
    NS_LOG_FUNCTION(this);
    // Delete the existing root qdisc
    // The root queue qidsc was installed when assigning IP addresses
    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<NetDevice> dev = m_routerDevices.Get(i);
        tc->DeleteRootQueueDiscOnDevice(dev);
    }

    // 1st layer:                 sp
    // 2nd layer: cs0, cs1, cs2, cs3, cs4, cs5, cs6, cs7
    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(m_routerDevices);

    m_routerQdiscFactory.Set("MaxSize", QueueSizeValue(m_routerConfig.prefetchBufferSize));

    // Install qdiscs for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        // layer 1: sp scheduler
        Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<PrioQueueDisc>();
        NS_ASSERT_MSG(rootQdisc, "StarSimBase: can not get root qdisc");
        rootQdisc->SetLayerId(QueueDisc::priority);
        rootQdisc->SetMaxSize(m_routerConfig.prefetchBufferSize);

        // layer 2: 8 priority
        for (uint32_t prio = 0; prio < TrafficManager::MAX_PRIORITY_NUM; prio++) {
            Ptr<OutputQueueDisc> leafQdisc = m_routerQdiscFactory.Create<OutputQueueDisc>();
            leafQdisc->SetLayerId(QueueDisc::fifo);
            NS_ASSERT_MSG(leafQdisc, "StarSimBase: cannot create leaf qdisc");
            Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
            leafCls->SetQueueDisc(leafQdisc);
            rootQdisc->AddQueueDiscClass(leafCls);
        }
    }
}

void
StarSimBase::TraceMmu()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();
    Ptr<VirtualOutputQueueManager> voqManager = m_router->GetObject<VirtualOutputQueueManager>();
    
    if (m_enableGlobalStatsTracing)
    {
        // global statistic
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "mmu-stats-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() 
            << "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts" 
            << std::endl;

        tm->TraceConnectWithoutContext(
            "PacketDrop",
            MakeBoundCallback(&TraceGlobalStats, stream));
        tm->TraceConnectWithoutContext(
            "PacketEnqueue",
            MakeBoundCallback(&TraceGlobalStats, stream));
        tm->TraceConnectWithoutContext(
            "PacketDequeue",
            MakeBoundCallback(&TraceGlobalStats, stream));
        tm->TraceConnectWithoutContext(
            "PacketEvict",
            MakeBoundCallback(&TraceGlobalStats, stream));
    }

    if (m_enableVOQUsageTracing) {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "voq-stats-" << m_simName  << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() 
            << "time,port,priority,sram_buffered_bytes,sram_buffer_occupy,dram_buffered_bytes,dram_buffer_occupy,total_buffered_bytes,total_dropped_bytes,total_dropped_pkts,state" 
            << std::endl;

        voqManager->TraceConnectWithoutContext(
            "PacketDrop",
            MakeBoundCallback(&TraceVOQUsage, stream));
        voqManager->TraceConnectWithoutContext(
            "PacketEnqueue",
            MakeBoundCallback(&TraceVOQUsage, stream));
        voqManager->TraceConnectWithoutContext(
            "PacketDequeue",
            MakeBoundCallback(&TraceVOQUsage, stream));
        voqManager->TraceConnectWithoutContext(
            "PacketEvict",
            MakeBoundCallback(&TraceVOQUsage, stream));
    }

    if (m_enablePacketArrivalTracing) {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "packet-admin-" << m_simName  << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() 
            << "time,port,priority,bm_result,uid" 
            << std::endl;

        tm->TraceConnectWithoutContext(
            "PacketArrive",
            MakeBoundCallback(&TracePacketArrival, stream));
    }
}

void
StarSimBase::TraceOnChipBuffer()
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();
    Ptr<OnChipBuffer> onChipBuffer = m_router->GetObject<OnChipBuffer>();

    if (m_enableSramBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "sram-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,free_sram_buffers,free_sram_bytes,allocated_sram_buffers,allocated_sram_bytes" << std::endl;

        onChipBuffer->TraceConnectWithoutContext(
            "SramWrite",
            MakeBoundCallback(&TraceSramBufferUsage, stream));
        onChipBuffer->TraceConnectWithoutContext(
            "SramRead",
            MakeBoundCallback(&TraceSramBufferUsage, stream));
    }

    if (m_enableSramThroughputTracing) {
        AsciiTraceHelper ascii;
        m_sramReadBytes = 0;
        m_sramWriteBytes = 0;
        std::stringstream traceFname;
        traceFname << "sram-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;

        onChipBuffer->TraceConnectWithoutContext(
            "SramReadDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_sramReadBytes));
        onChipBuffer->TraceConnectWithoutContext(
            "SramWriteDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_sramWriteBytes));

        Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            stream,
                            &m_sramReadBytes,
                            &m_sramWriteBytes,
                            0,
                            0,
                            m_sramThroughputMeasureWindow);
    }
}

void
StarSimBase::TraceOffChipBuffer()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();
    Ptr<OffChipBuffer> offChipBuffer = m_router->GetObject<OffChipBuffer>();

    if (m_enableWriteBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "wbuffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,free_wbuffer_buffers,free_wbuffer_bytes,allocated_wbuffer_buffers,allocated_wbuffer_bytes" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferWrite",
            MakeBoundCallback(&TraceWriteBufferUsage, stream));
        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferRead",
            MakeBoundCallback(&TraceWriteBufferUsage, stream));
    }

    if (m_enableDramBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "dram-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,free_dram_buffers,free_dram_bytes,allocated_dram_buffers,allocated_dram_bytes" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "DramWrite",
            MakeBoundCallback(&TraceDramBufferUsage, stream));
        offChipBuffer->TraceConnectWithoutContext(
            "DramRead",
            MakeBoundCallback(&TraceDramBufferUsage, stream));
    }

    // Note: for Wcache The Write throughput is the Bandwidth 
    // from Outside writing into WCache. But for Read Bandwidth,
    // it only to log the Port Wcache read Bandwidth, to compare
    // the read bandwidth.
    if (m_enableWBufferThroughputTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "wbuffer-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
        
        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferReadDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferWriteDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_wbufferWriteBytes));

        Simulator::Schedule(m_startTime + m_wbufferThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            stream,
                            &m_wbufferReadBytes,
                            &m_wbufferWriteBytes,
                            0,
                            0,
                            m_wbufferThroughputMeasureWindow);
    }

    if (m_enableHbmThroughputTracing)
    {
        AsciiTraceHelper ascii;
        m_hbmReadBytes = 0;
        m_hbmWriteBytes = 0;
        std::stringstream traceFname;
        traceFname << "dram-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;
        
        offChipBuffer->TraceConnectWithoutContext(
            "DramReadDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "DramWriteDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_hbmWriteBytes));
        Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            stream,
                            &m_hbmReadBytes,
                            &m_hbmWriteBytes,
                            0,
                            0,
                            m_hbmThroughputMeasureWindow);
    }

    if (m_enableDramSchedulerTracing) {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "dram-scheduler-stats-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,recv_write_bytes,recv_write_pkts,issue_write_bytes,issue_write_pkts,cancel_write_bytes,cancel_write_pkts,recv_read_bytes,recv_read_pkts,issue_read_bytes,issue_read_pkts,forward_read_bytes,forward_read_pkts" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "DramSchedulerEnqueue", 
            MakeBoundCallback(&TraceDramScheduler, stream
        ));

        offChipBuffer->TraceConnectWithoutContext(
            "DramSchedulerDequeue", 
            MakeBoundCallback(&TraceDramScheduler, stream
        ));
    }
}

void
StarSimBase::TracePort()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();

    if (m_enablePortThroughputTracing) {
        // trace all router ports
        for (uint32_t i = 0; i < m_nHost; i++) {
            Ptr<NetDevice> nd = m_routerDevices.Get(i);
            nd->TraceConnectWithoutContext(
                "PhyTxEnd", 
                MakeBoundCallback(&TracePortTxComplete, &m_portSendBytes)
            );
        }

        for (uint32_t pid = 0; pid < m_routerDevices.GetN(); pid++) {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "port-throughput-" << m_simName << "-port-" << pid << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,send_rate" << std::endl;

            Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                &TracePortThroughput,
                                stream,
                                &m_portSendBytes[pid],
                                m_portThroughputMeasureWindow);
        }
    }

    if (m_enablePacketReadLatencyTracing) {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "packet-read-latency-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,port,priority,start,queue_end,arrive,depart,end,delay,queuing_delay,memory_delay,actual_delay" << std::endl;

        tm->TraceConnectWithoutContext(
                "PortSend",
                MakeBoundCallback(&TracePacketReadDelay, stream));   
    }
}

} // namespace hb

} // namespace ns3
