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

    m_enableDramThroughputTracing = false;
    m_enableWCacheThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enablePortThroughputTracing = false;

    m_enableSramBufferUsageTracing = false;
    m_enableWCacheUsageTracing = false;
    m_enableDramBufferUsageTracing = false;
    m_enableTrafficManagerStatsTracing = false;
    m_enableCongestedVoqTracing = false;
    m_enableVOQStatsTracing = false;
    m_enablePacketArrivalTracing = false;
    m_enablePacketReadLatencyTracing = false;
    m_enableDramSchedulerTracing = false;
    m_enableEgressPortTracing = false;

    m_dramReadBytes = 0;
    m_dramWriteBytes = 0;
    m_sramWriteBytes = 0;
    m_sramReadBytes = 0;
    m_wcacheWriteBytes = 0;
    m_wcacheReadBytes = 0;
    m_routerVoqMaxQueueSizeBytes = 0;
    m_hostQueueDiscBytes = 1500 << 10;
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
StarSimBase::EnableDramThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableDramThroughputTracing = true;
    m_dramThroughputMeasureWindow = measureWindow;
}

void
StarSimBase::EnableWCacheThroughputTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);
    m_enableWCacheThroughputTracing = true;
    m_wcacheThroughputMeasureWindow = measureWindow;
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
StarSimBase::EnableWCacheUsageTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableWCacheUsageTracing = true;
}

void
StarSimBase::EnableVOQStatsTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableVOQStatsTracing = true;
}

void
StarSimBase::EnableTrafficManagerStatsTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableTrafficManagerStatsTracing = true;
}

void
StarSimBase::EnableCongestedVoqTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableCongestedVoqTracing = true;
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

void
StarSimBase::EnableEgressPortTracing()
{
    NS_LOG_FUNCTION(this);
    m_enableEgressPortTracing = true;
}

void
StarSimBase::EnableAllTracing(Time measureWindow)
{
    NS_LOG_FUNCTION(this);

    EnableDramThroughputTracing(measureWindow);
    EnableWCacheThroughputTracing(measureWindow);
    EnableSramThroughputTracing(measureWindow);
    EnableSramBufferUsageTracing();
    EnableDramBufferUsageTracing();
    EnableWCacheUsageTracing();
    EnableVOQStatsTracing();
    EnableTrafficManagerStatsTracing();
    EnableCongestedVoqTracing();
    // EnablePortThroughputTracing(measureWindow);
    // EnablePacketReadLatencyTracing();
    EnablePacketArrivalTracing();
    // EnableDramSchedulerTracing();
    // EnableEgressPortTracing();
}

void
StarSimBase::SetTracePorts(const std::vector<uint32_t>& ports)
{
    NS_LOG_FUNCTION(this);
    m_tracePorts = ports;
    std::sort(m_tracePorts.begin(), m_tracePorts.end());
    m_tracePorts.erase(std::unique(m_tracePorts.begin(), m_tracePorts.end()), m_tracePorts.end());
}

void
StarSimBase::ClearTracePorts()
{
    NS_LOG_FUNCTION(this);
    m_tracePorts.clear();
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
StarSimBase::SetRouterConfig(TrafficManagerConfig routerConfig)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig = routerConfig;
}

const TrafficManagerConfig&
StarSimBase::GetRouterConfig() const
{
    NS_LOG_FUNCTION(this);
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
StarSimBase::SetNTrafficClass(uint32_t nTrafficClass)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.nTrafficClass = nTrafficClass;
}

uint32_t
StarSimBase::GetNTrafficClass() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.nTrafficClass;
}

void
StarSimBase::SetSramBufferSize(uint32_t sramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.sramBufferSize = sramBufferSize;
}

uint32_t
StarSimBase::GetSramBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.sramBufferSize;
}

void
StarSimBase::SetSramBufferNum(uint32_t sramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.sramBufferNum = sramBufferNum;
}

uint32_t
StarSimBase::GetSramBufferNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.sramBufferNum;
}

void
StarSimBase::SetDramBufferSize(uint32_t dramBufferSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramBufferSize = dramBufferSize;
}

uint32_t
StarSimBase::GetDramBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramBufferSize;
}

void
StarSimBase::SetDramBufferNum(uint32_t dramBufferNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramBufferNum = dramBufferNum;
}

uint32_t
StarSimBase::GetDramBufferNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramBufferNum;
}

void
StarSimBase::SetWCacheChunckSize(uint32_t wcacheChunckSize)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.wcacheChunckSize = wcacheChunckSize;
}

uint32_t
StarSimBase::GetWCacheChunckSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.wcacheChunckSize;
}

void
StarSimBase::SetWCacheChunckNum(uint32_t wcacheChunckNum)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.wcacheChunckNum = wcacheChunckNum;
}

uint32_t
StarSimBase::GetWCacheChunckNum() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.wcacheChunckNum;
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
StarSimBase::SetDramClockPeriod(Time period)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.dramClockPeriod = period;
}

Time
StarSimBase::GetDramClockPeriod() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.dramClockPeriod;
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
StarSimBase::SetEgressBufferSize(uint64_t size)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.egressBufferSize = size;
}

uint64_t
StarSimBase::GetEgressBufferSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.egressBufferSize;
}

void
StarSimBase::SetRouterVoqMaxQueueSize(uint64_t sizeBytes)
{
    NS_LOG_FUNCTION(this << sizeBytes);
    m_routerVoqMaxQueueSizeBytes = sizeBytes;
}

uint64_t
StarSimBase::GetRouterVoqMaxQueueSize() const
{
    NS_LOG_FUNCTION(this);
    return m_routerVoqMaxQueueSizeBytes;
}

void
StarSimBase::SetBMPolicy(TrafficManagerConfig::BufferManagerPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.bmPolicy = policy;
}

TrafficManagerConfig::BufferManagerPolicy
StarSimBase::GetBMPolicy() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.bmPolicy;
}

void
StarSimBase::SetBufferModel(TrafficManagerConfig::BufferModel model)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.bufferModel = model;
}

TrafficManagerConfig::BufferModel
StarSimBase::GetBufferModel() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.bufferModel;
}

bool
StarSimBase::ConfigureDtVariant(const std::string& name)
{
    NS_LOG_FUNCTION(this << name);
    return m_routerConfig.ConfigureDtVariant(name);
}

bool
StarSimBase::ConfigureBbmVariant(const std::string& name)
{
    NS_LOG_FUNCTION(this << name);
    return m_routerConfig.ConfigureBbmVariant(name);
}

void
StarSimBase::SetAdminPolicy(TrafficManagerConfig::AdmissionPolicy policy)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.admissionPolicy = policy;
}

TrafficManagerConfig::AdmissionPolicy
StarSimBase::GetAdminPolicy() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.admissionPolicy;
}

void
StarSimBase::SetScheduleHierarchy(TrafficManagerConfig::ScheduleHierarchy qos)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.schedulerHierarchy = qos;
}

TrafficManagerConfig::ScheduleHierarchy
StarSimBase::GetScheduleHierarchy() const
{
    NS_LOG_FUNCTION(this);
    return m_routerConfig.schedulerHierarchy;
}

void
StarSimBase::AddProtectedQueue(uint32_t port, uint32_t tc)
{
    NS_LOG_FUNCTION(this);
    m_routerConfig.m_protectedMap.emplace_back(port, tc);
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
    p2pHelper.SetQueue("ns3::DropTailQueue",
                       "MaxSize",
                       QueueSizeValue(QueueSize("2p"))); // default 2 packets of tx queue
    p2pHelper.SetChannelAttribute("Delay", TimeValue(m_linkDelay));
    p2pHelper.SetDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));
    for (uint32_t port = 0; port < m_nHost; port++)
    {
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
    std::cout << "install tm" << std::endl;
    Ptr<TrafficManager> tm = tmHelper.Install(m_router);
    NS_ASSERT_MSG(tm, "StarSimBase::SetupSwitch: create traffic manager failed");

    std::cout << "install tm done" << std::endl;
    uint32_t nPort = tm->GetNPort();
    NS_ASSERT_MSG(nPort == m_nHost, "StarSimBase: router port num misbatch");

    Ptr<VirtualOutputQueueManager> voqManager = tm->GetVOQManager();
    NS_ASSERT_MSG(voqManager, "StarSimBase::SetupSwitch: missing VOQ manager");
    if (m_routerVoqMaxQueueSizeBytes > 0)
    {
        for (uint32_t port = 0; port < nPort; ++port)
        {
            for (uint32_t tc = 0; tc < tm->GetNTrafficClass(); ++tc)
            {
                voqManager->SetMaxQueueSize(tm->MapVOQId(port, tc), m_routerVoqMaxQueueSizeBytes);
            }
        }
    }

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
    if (offChipBuffer == nullptr)
    {
        return;
    }

    Ptr<MemorySystem> memorySystem = offChipBuffer->GetMemorySystem();

    NS_ASSERT_MSG(memorySystem, "StarSimBase::AttatchMemorySystem: cannot get memory system");

    m_starSim->SetMemorySystem(memorySystem);
}

void
StarSimBase::Finish()
{
    NS_LOG_FUNCTION(this);

    Ptr<OffChipBuffer> off_chip_buffer = m_router->GetObject<OffChipBuffer>();
    Ptr<MemorySystem> memorySystem;
    if (off_chip_buffer)
    {
        memorySystem = off_chip_buffer->GetMemorySystem();
    }

    if (memorySystem)
    {
        memorySystem->Finalize();
    }
    SimHelper::Finish();
}

void
StarSimBase::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);
    TrafficControlHelper tcHelper;

    tcHelper.SetRootQueueDisc(
        "ns3::FifoQueueDisc",
        "MaxSize",
        QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_hostQueueDiscBytes)));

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
StarSimBase::SetHostQueueDiscBytes(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_hostQueueDiscBytes = size;
}

uint64_t
StarSimBase::GetHostQueueDiscBytes() const
{
    NS_LOG_FUNCTION(this);
    return m_hostQueueDiscBytes;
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

    m_routerQdiscFactory.Set(
        "MaxSize",
        QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, m_routerConfig.egressBufferSize)));

    // Install qdiscs for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        // layer 1: sp scheduler
        Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<PrioQueueDisc>();
        NS_ASSERT_MSG(rootQdisc, "StarSimBase: can not get root qdisc");
        rootQdisc->SetLayerId(QueueDisc::priority);
        rootQdisc->SetMaxSize(QueueSize(QueueSizeUnit::BYTES, m_routerConfig.egressBufferSize));

        // layer 2: 8 priority
        for (uint32_t prio = 0; prio < TrafficManager::MAX_TC_NUM; prio++)
        {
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
StarSimBase::TraceTrafficManager()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();
    Ptr<VirtualOutputQueueManager> voqManager = m_router->GetObject<VirtualOutputQueueManager>();

    if (m_enableTrafficManagerStatsTracing)
    {
        // global statistic
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "tm-stats-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream()
            << "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,"
               "total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts,"
               "sram_dropped_pkts,sram_dropped_bytes,dram_dropped_pkts,dram_dropped_bytes,aqm_"
               "dropped_pkts,aqm_dropped_bytes"
            << std::endl;

        tm->TraceConnectWithoutContext("PacketDrop",
                                       MakeBoundCallback(&TraceTrafficManagerStats, stream));
        tm->TraceConnectWithoutContext("PacketEnqueue",
                                       MakeBoundCallback(&TraceTrafficManagerStats, stream));
        tm->TraceConnectWithoutContext("PacketDequeue",
                                       MakeBoundCallback(&TraceTrafficManagerStats, stream));
        tm->TraceConnectWithoutContext("PacketEvict",
                                       MakeBoundCallback(&TraceTrafficManagerStats, stream));
    }

    if (m_enableCongestedVoqTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "tm-congested-voq-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,congested_voq_count" << std::endl;
        TraceCongestedVoqCount(stream, voqManager->GetNCongestedVOQ(), m_router);

        voqManager->TraceConnectWithoutContext("CongestedVoqCount",
                                               MakeBoundCallback(&TraceCongestedVoqCount, stream));
    }

    if (m_enableVOQStatsTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "voq-stats-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream()
            << "time,port,priority,vod_id,sram_buffered_bytes,sram_buffered_pkts,sram_buffer_"
               "occupy,dram_buffered_bytes,dram_buffered_pkts,dram_buffer_occupy,total_buffered_"
               "bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts,state,sram_unique_"
               "dequeue_pkts,dram_unique_dequeue_pkts,sram_unique_dequeue_prob"
            << std::endl;

        voqManager->TraceConnectWithoutContext("PacketDrop",
                                               MakeBoundCallback(&TraceVOQStats, stream));
        voqManager->TraceConnectWithoutContext("PacketEnqueue",
                                               MakeBoundCallback(&TraceVOQStats, stream));
        voqManager->TraceConnectWithoutContext("PacketDequeue",
                                               MakeBoundCallback(&TraceVOQStats, stream));
        voqManager->TraceConnectWithoutContext("PacketEvict",
                                               MakeBoundCallback(&TraceVOQStats, stream));
    }

    if (m_enablePacketArrivalTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "packet-admin-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,port,priority,bm_result,rank,uid" << std::endl;

        tm->TraceConnectWithoutContext("PacketArrive",
                                       MakeBoundCallback(&TracePacketArrival, stream));
    }

    if (m_enablePacketReadLatencyTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "packet-read-latency-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,port,priority,start,queue_end,arrive,depart,end,delay,"
                                "queuing_delay,memory_delay,actual_delay"
                             << std::endl;

        tm->TraceConnectWithoutContext("PacketReadLatency",
                                       MakeBoundCallback(&TracePacketReadDelay, stream));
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
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream()
            << "time,free_sram_buffers,free_sram_bytes,allocated_sram_buffers,allocated_sram_bytes"
            << std::endl;

        onChipBuffer->TraceConnectWithoutContext("SramBufferAlloc",
                                                 MakeBoundCallback(&TraceSramBufferUsage, stream));
        onChipBuffer->TraceConnectWithoutContext("SramBufferFree",
                                                 MakeBoundCallback(&TraceSramBufferUsage, stream));
    }

    if (m_enableSramThroughputTracing)
    {
        AsciiTraceHelper ascii;
        m_sramReadBytes = 0;
        m_sramWriteBytes = 0;
        std::stringstream traceFname;
        traceFname << "sram-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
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
    if (offChipBuffer == nullptr)
    {
        return;
    }

    if (m_enableWCacheUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "wcache-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,free_wbuffer_buffers,free_wbuffer_bytes,allocated_wbuffer_"
                                "buffers,allocated_wbuffer_bytes"
                             << std::endl;

        offChipBuffer->TraceConnectWithoutContext("WcacheAlloc",
                                                  MakeBoundCallback(&TraceWCacheUsage, stream));
        offChipBuffer->TraceConnectWithoutContext("WcacheFree",
                                                  MakeBoundCallback(&TraceWCacheUsage, stream));
    }

    if (m_enableDramBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "dram-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream()
            << "time,free_dram_buffers,free_dram_bytes,allocated_dram_buffers,allocated_dram_bytes"
            << std::endl;

        offChipBuffer->TraceConnectWithoutContext("DramBufferAlloc",
                                                  MakeBoundCallback(&TraceDramBufferUsage, stream));
        offChipBuffer->TraceConnectWithoutContext("DramBufferFree",
                                                  MakeBoundCallback(&TraceDramBufferUsage, stream));
    }

    // Note: for Wcache The Write throughput is the Bandwidth
    // from Outside writing into WCache. But for Read Bandwidth,
    // it only to log the Port Wcache read Bandwidth, to compare
    // the read bandwidth.
    if (m_enableWCacheThroughputTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "wcache-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "WcacheReadDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_wcacheReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "WcacheWriteDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_wcacheWriteBytes));

        Simulator::Schedule(m_startTime + m_wcacheThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            stream,
                            &m_wcacheReadBytes,
                            &m_wcacheWriteBytes,
                            0,
                            0,
                            m_wcacheThroughputMeasureWindow);
    }

    if (m_enableDramThroughputTracing)
    {
        AsciiTraceHelper ascii;
        m_dramReadBytes = 0;
        m_dramWriteBytes = 0;
        std::stringstream traceFname;
        traceFname << "dram-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "start,end,read_rate,write_rate,total_rate" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "DramReadDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_dramReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "DramWriteDone",
            MakeBoundCallback(&TraceMemoryRwComplete, &m_dramWriteBytes));
        Simulator::Schedule(m_startTime + m_dramThroughputMeasureWindow,
                            &TraceMemoryThroughput,
                            stream,
                            &m_dramReadBytes,
                            &m_dramWriteBytes,
                            0,
                            0,
                            m_dramThroughputMeasureWindow);
    }

    if (m_enableDramSchedulerTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "dram-scheduler-stats-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream()
            << "time,recv_write_bytes,recv_write_pkts,issue_write_bytes,issue_write_pkts,cancel_"
               "write_bytes,cancel_write_pkts,recv_read_bytes,recv_read_pkts,issue_read_bytes,"
               "issue_read_pkts,forward_read_bytes,forward_read_pkts"
            << std::endl;

        offChipBuffer->TraceConnectWithoutContext("DramSchedulerEnqueue",
                                                  MakeBoundCallback(&TraceDramScheduler, stream));

        offChipBuffer->TraceConnectWithoutContext("DramSchedulerDequeue",
                                                  MakeBoundCallback(&TraceDramScheduler, stream));
    }
}

void
StarSimBase::TracePort()
{
    NS_LOG_FUNCTION(this);
    Ptr<TrafficManager> tm = m_router->GetObject<TrafficManager>();

    if (m_enablePortThroughputTracing)
    {
        std::vector<uint32_t> tracePorts = m_tracePorts;
        if (tracePorts.empty())
        {
            tracePorts.resize(m_nHost);
            for (uint32_t i = 0; i < m_nHost; i++)
            {
                tracePorts[i] = i;
            }
        }

        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "port-tx-complete-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,port,size,uid" << std::endl;

        for (uint32_t i : tracePorts)
        {
            NS_ASSERT_MSG(i < m_nHost, "StarSimBase::TracePort: trace port out of range");
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "port-tx-complete-" << m_simName << "-port-" << i << ".csv";
            Ptr<OutputStreamWrapper> perPortStream =
                ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
            *perPortStream->GetStream() << "time,size,uid" << std::endl;

            AsciiTraceHelper throughputAscii;
            std::stringstream throughputFname;
            throughputFname << "port-throughput-" << m_simName << "-port-" << i << ".csv";
            Ptr<OutputStreamWrapper> throughputStream =
                throughputAscii.CreateFileStream(throughputFname.str());
            *throughputStream->GetStream() << "start,end,send_rate" << std::endl;

            Ptr<NetDevice> nd = m_routerDevices.Get(i);
            nd->TraceConnectWithoutContext(
                "PhyTxEnd",
                MakeBoundCallback(&TracePortTxCompleteWithPort, stream, i));
            nd->TraceConnectWithoutContext(
                "PhyTxEnd",
                MakeBoundCallback(&TracePortTxComplete, perPortStream, &m_portSendBytes[i]));

            Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                &TracePortThroughput,
                                throughputStream,
                                &m_portSendBytes[i],
                                m_portThroughputMeasureWindow);
        }
    }

    if (m_enableEgressPortTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "egress-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream =
            ascii.CreateFileStream(ResolveOutputPath(traceFname.str()));
        *stream->GetStream() << "time,port,egress_buffer_usage" << std::endl;

        tm->TraceConnectWithoutContext(
            "EgressBufferUsage",
            MakeBoundCallback(&TraceSelectedEgressBufferUsage, stream, &m_tracePorts));
    }
}

} // namespace hb

} // namespace ns3
