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
    // Set The FIFO leaf Max Size to be 100,000 packet to avoid unnecessary
    // scheduler drops.
    // Prefetch Buffer Size
    m_routerQdiscFactory.Set("MaxSize", QueueSizeValue(QueueSize("64KB")));

    m_enableHbmThroughputTracing = false;
    m_enableWBufferThroughputTracing = false;
    m_enableSramThroughputTracing = false;
    m_enablePortThroughputTracing = false;

    m_enableSramBufferUsageTracing = false;
    m_enableWriteBufferUsageTracing = false;
    m_enableDramBufferUsageTracing = false;
    m_enableGlobalStatsTracing = false;
    m_enableVOQUsageTracing = false;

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

void
StarSimBase::ConfigTopology(uint32_t numSpokes, DataRate linkCapacity, Time linkDelay)
{
    NS_LOG_FUNCTION(this << numSpokes << linkCapacity << linkDelay);
    ConfigTopology(numSpokes, 1, linkCapacity, linkDelay, linkCapacity, linkDelay);
}

void
StarSimBase::ConfigTopology(uint32_t numSpokes,
                              uint32_t numReceivers,
                              DataRate recvLinkCapacity,
                              Time recvLinkDelay,
                              DataRate sendLinkCapacity,
                              Time sendLinkDelay)
{
    NS_LOG_FUNCTION(this << numSpokes << numReceivers << recvLinkCapacity << recvLinkDelay
                         << sendLinkCapacity << sendLinkDelay);
    NS_ASSERT(numReceivers > 0);
    NS_ASSERT(numSpokes > numReceivers);
    m_nReceivers = numReceivers;
    m_nSpokes = numSpokes;
    m_recvLinkCapacity = recvLinkCapacity;
    m_recvLinkDelay = recvLinkDelay;
    m_sendLinkCapacity = sendLinkCapacity;
    m_sendLinkDelay = sendLinkDelay;
}

void
StarSimBase::CreateTopology()
{
    NS_LOG_FUNCTION(this);
    m_hub = CreateObject<Node>();
    m_spokes.Create(m_nSpokes);

    PointToPointHelper sendP2pHelper;
    sendP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(m_sendLinkCapacity));
    sendP2pHelper.SetChannelAttribute("Delay", TimeValue(m_sendLinkDelay));
    sendP2pHelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("2p")));

    PointToPointHelper recvP2pHelper;
    recvP2pHelper.SetDeviceAttribute("DataRate", DataRateValue(m_recvLinkCapacity));
    recvP2pHelper.SetChannelAttribute("Delay", TimeValue(m_recvLinkDelay));
    recvP2pHelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(m_reorderQueueSize));

    NS_LOG_LOGIC("Install links");
    for (uint32_t i = 0; i < m_nReceivers; ++i)
    {
        NetDeviceContainer nd = recvP2pHelper.Install(m_hub, m_spokes.Get(i));
        m_hubDevices.Add(nd.Get(0));
        m_spokeDevices.Add(nd.Get(1));
    }

    for (uint32_t i = m_nReceivers; i < m_nSpokes; ++i)
    {
        NetDeviceContainer nd = sendP2pHelper.Install(m_hub, m_spokes.Get(i));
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
StarSimBase::SetupSwitch()
{
    NS_LOG_FUNCTION(this);
    SwitchMmuHelper mmuHelper(m_configPath);
    Ptr<SwitchMmu> mmu = mmuHelper.Install(m_hub);

    uint32_t nPort = mmu->GetNPort();
    // uint32_t nPriority = mmu->GetNPriority();

    m_portSendBytes.resize(nPort, 0);
}

void
StarSimBase::SetupConfig(const std::string& configPath) 
{
    NS_LOG_FUNCTION(this);

    m_configPath = configPath;
}

void
StarSimBase::SetupSimulator() 
{
    NS_LOG_FUNCTION(this);

    m_switch_star_sim = m_simulatorFactory.Create<SwitchSimulatorImpl>();

    Simulator::SetImplementation(m_switch_star_sim);
}

void
StarSimBase::AttachMemorySystem()
{
    NS_LOG_FUNCTION(this);
    
    Ptr<OffChipBuffer> off_chip_buffer = m_hub->GetObject<OffChipBuffer>();
    Ptr<MemorySystem> memorySystem = off_chip_buffer->GetMemorySystem();

    m_switch_star_sim->SetMemorySystem(memorySystem);
}

void
StarSimBase::Finish()
{
    NS_LOG_FUNCTION(this);
    
    Ptr<OffChipBuffer> off_chip_buffer = m_hub->GetObject<OffChipBuffer>();
    Ptr<MemorySystem> memorySystem = off_chip_buffer->GetMemorySystem();

    memorySystem->Finalize();
    SimHelper::Finish();
}

void
StarSimBase::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);
    TrafficControlHelper tcHelper;
    // Never drop packets inside the host queue
    // tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
    //                           "MaxSize",
    //                           QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 3 * GetMaxCwnd())));
    
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 1500 << 10)));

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
StarSimBase::SetupRouterQueueDisc()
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

    // 1st layer:                 sp
    // 2nd layer: cs0, cs1, cs2, cs3, cs4, cs5, cs6, cs7
    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(m_hubDevices);

    // Install qdiscs for each output port
    for (uint32_t i = 0; i < m_nSpokes; i++)
    {
        // layer 1: sp scheduler
        Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<PrioQueueDisc>();
        rootQdisc->SetLayerId(QueueDisc::priority);

        // layer 2: 8 priority
        for (uint32_t prio = 0; prio < 8; prio++) {
            Ptr<FifoQueueDisc> leafQdisc = m_routerQdiscFactory.Create<FifoQueueDisc>();
            Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
            leafCls->SetQueueDisc(leafQdisc);
            rootQdisc->AddQueueDiscClass(leafCls);
        }
    }
}

// void
// StarSimBase::TraceSocket()
// {
//     NS_LOG_FUNCTION(this);
//     if (m_enablePortThroughputTracing)
//     {
//         for (uint32_t pid = 0; pid < m_hubDevices.GetN(); pid++)
//         {
//             AsciiTraceHelper ascii;
//             std::stringstream traceFname;
//             traceFname << "port-throughput-" << m_simName << "-p" << pid << ".csv";
//             Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//             *stream->GetStream() << "start,end,sendRate" << std::endl;

//             Ptr<NetDevice> dev = m_hubDevices.Get(pid);
//             Ptr<PointToPointReorderNetDevice> reorder =
//                 StaticCast<PointToPointReorderNetDevice>(dev);
//             reorder->TraceConnectWithoutContext(
//                 "ReorderPhyTxEnd",
//                 MakeBoundCallback(&TracePortTxComplete, &m_portSendBytes));

//             Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
//                                 &TracePortThroughput,
//                                 stream,
//                                 &m_portSendBytes[pid],
//                                 m_portThroughputMeasureWindow);
//         }
//     }

//     if (m_enableQueueThroughputTracing)
//     {
//         for (uint32_t port = 0; port < m_hubDevices.GetN(); port++)
//         {
//             Ptr<NetDevice> dev = m_hubDevices.Get(port);
//             Ptr<PointToPointReorderNetDevice> reorder =
//                 StaticCast<PointToPointReorderNetDevice>(dev);
//             reorder->TraceConnectWithoutContext(
//                 "ReorderPhyTxEnd",
//                 MakeBoundCallback(&TraceQueueTxComplete, &m_queueSendBytes));

//             Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
//             for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
//             {
//                 for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
//                 {
//                     AsciiTraceHelper ascii;
//                     std::stringstream traceFname;
//                     traceFname << "queue-throughput-" << m_simName << "-p" << port << "-pri" << pri
//                                << "-q" << qId << ".csv";
//                     Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//                     *stream->GetStream() << "start,end,sendRate" << std::endl;

//                     Simulator::Schedule(m_startTime + m_queueThroughputMeasureWindow,
//                                         &TraceQueueThroughput,
//                                         stream,
//                                         &m_queueSendBytes[port][pri][qId],
//                                         m_queueThroughputMeasureWindow);
//                 }
//             }
//         }
//     }

//     if (m_enableSqThroughputTracing)
//     {
//         for (uint32_t port = 0; port < m_hubDevices.GetN(); port++)
//         {
//             Ptr<NetDevice> dev = m_hubDevices.Get(port);
//             Ptr<PointToPointReorderNetDevice> reorder =
//                 StaticCast<PointToPointReorderNetDevice>(dev);
//             reorder->TraceConnectWithoutContext(
//                 "ReorderPhyTxEnd",
//                 MakeBoundCallback(&TraceSqTxComplete, &m_sqSendBytes));

//             for (uint32_t sq = 0; sq < 20; sq++)
//             {
//                 AsciiTraceHelper ascii;
//                 std::stringstream traceFname;
//                 traceFname << "sq-throughput-" << m_simName << "-p" << port << "-sq" << sq << ".csv";    
//                 Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//                 *stream->GetStream() << "start,end,sendRate" << std::endl;

//                 Simulator::Schedule(m_startTime + m_sqThroughputMeasureWindow,
//                                     &TraceSqThroughput,
//                                     stream,
//                                     &m_sqSendBytes[port][sq],
//                                     m_sqThroughputMeasureWindow);
//             }
//         }
//     }
// }

void
StarSimBase::TraceMmu()
{
    NS_LOG_FUNCTION(this);
    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
    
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

        mmu->TraceConnectWithoutContext(
            "PacketDrop",
            MakeBoundCallback(&TraceGlobalStats, stream));
        mmu->TraceConnectWithoutContext(
            "PacketEnqueue",
            MakeBoundCallback(&TraceGlobalStats, stream));
        mmu->TraceConnectWithoutContext(
            "PacketDequeue",
            MakeBoundCallback(&TraceGlobalStats, stream));
        mmu->TraceConnectWithoutContext(
            "PacketEvict",
            MakeBoundCallback(&TraceGlobalStats, stream));
    }

    if (m_enableVOQUsageTracing) {
        uint32_t nPort = mmu->GetNPort();
        uint32_t nPriority = mmu->GetNPriority();

        for (uint32_t port = 0; port < nPort; port++) {
            for (uint32_t prio = 0; prio < nPriority; prio++) {
                AsciiTraceHelper ascii;
                std::stringstream traceFname;
                traceFname << "voq-stats-" << m_simName << "-port" << port << "-prio" << prio << ".csv";
                Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
                *stream->GetStream() 
                    << "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts" 
                    << std::endl;

                mmu->TraceConnectWithoutContext(
                    "PacketDrop",
                    MakeBoundCallback(&TraceVOQUsage, stream));
                mmu->TraceConnectWithoutContext(
                    "PacketEnqueue",
                    MakeBoundCallback(&TraceVOQUsage, stream));
                mmu->TraceConnectWithoutContext(
                    "PacketDequeue",
                    MakeBoundCallback(&TraceVOQUsage, stream));
                mmu->TraceConnectWithoutContext(
                    "PacketEvict",
                    MakeBoundCallback(&TraceVOQUsage, stream));
            }
        }
    }
}

void
StarSimBase::TraceOnChipBuffer()
{
    NS_LOG_FUNCTION(this);

    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
    Ptr<OnChipBuffer> onChipBuffer = m_hub->GetObject<OnChipBuffer>();

    if (m_enableSramBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "sram-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,on_chip_buffer" << std::endl;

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
        *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;

        onChipBuffer->TraceConnectWithoutContext(
            "SramRead",
            MakeBoundCallback(&TraceSramRwComplete, &m_sramReadBytes));
        onChipBuffer->TraceConnectWithoutContext(
            "SramWrite",
            MakeBoundCallback(&TraceSramRwComplete, &m_sramWriteBytes));

        Simulator::Schedule(m_startTime + m_sramThroughputMeasureWindow,
                            &TraceThroughput,
                            stream,
                            &m_sramReadBytes,
                            &m_sramWriteBytes,
                            0,
                            0,
                            m_sramThroughputMeasureWindow);

        // if (m_enableQueueSramTracing)
        // {
        //     // Usage
        //     AsciiTraceHelper ascii_usage;
        //     std::stringstream traceFname_usage;
        //     traceFname_usage << "queue-sram-usage-" << m_simName << ".csv";
        //     Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
        //     *stream_usage->GetStream() << "time,port,pri,queue,sram" << std::endl;
        //     for (uint32_t port = 0; port < m_hubDevices.GetN(); port++)
        //     {
        //         // Queue Sram Throughput and Usage Log.
        //         // Throughput
        //         AsciiTraceHelper ascii_th_read;
        //         std::stringstream traceFnameth_read;
        //         traceFnameth_read << "queue-sram-read-throughput-" << m_simName << "-p" << port << ".csv";
        //         Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
        //         *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

        //         // Queue Sram Throughput and Usage Log.
        //         // Throughput
        //         AsciiTraceHelper ascii_th_write;
        //         std::stringstream traceFnameth_write;
        //         traceFnameth_write << "queue-sram-write-throughput-" << m_simName << "-p" << port << ".csv";
        //         Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
        //         *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
        //         for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
        //         {
        //             for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
        //             {
        //                 Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
        //                                     &TraceQueueBufferThroughput,
        //                                     streamth_read,
        //                                     &m_qSramReadBytes[port][pri][qId],
        //                                     0,
        //                                     pri,
        //                                     qId,
        //                                     m_queueSramMeasureWindow);

        //                 Simulator::Schedule(m_startTime + m_queueSramMeasureWindow,
        //                                     &TraceQueueBufferThroughput,
        //                                     streamth_write,
        //                                     &m_qSramWriteBytes[port][pri][qId],
        //                                     0,
        //                                     pri,
        //                                     qId,
        //                                     m_queueSramMeasureWindow);
        //             }
        //         }
        //     }
        //     mmu->TraceConnectWithoutContext(
        //         "SramReadComplete",
        //         MakeBoundCallback(&TraceSramBufferUsage, stream_usage, &m_qSramLength, PacketRead));
        //     mmu->TraceConnectWithoutContext(
        //         "SramWriteComplete",
        //         MakeBoundCallback(&TraceSramBufferUsage, stream_usage, &m_qSramLength, PacketWrite));
        // }
    }
}

void
StarSimBase::TraceOffChipBuffer()
{
    NS_LOG_FUNCTION(this);
    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();
    Ptr<OffChipBuffer> offChipBuffer = m_hub->GetObject<OffChipBuffer>();

    if (m_enableWriteBufferUsageTracing)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceFname;
        traceFname << "write-buffer-usage-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "time,write_buffer" << std::endl;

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
        *stream->GetStream() << "time,dram_buffer" << std::endl;

        offChipBuffer->TraceConnectWithoutContext(
            "DramWrite",
            MakeBoundCallback(&TraceWriteBufferUsage, stream));
        offChipBuffer->TraceConnectWithoutContext(
            "DramRead",
            MakeBoundCallback(&TraceWriteBufferUsage, stream));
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
        *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;
        
        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferReadDone",
            MakeBoundCallback(&TraceWBufferRwComplete, &m_wbufferReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "WriteBufferWriteDone",
            MakeBoundCallback(&TraceWBufferRwComplete, &m_wbufferWriteBytes));

        Simulator::Schedule(m_startTime + m_wbufferThroughputMeasureWindow,
                            &TraceThroughput,
                            stream,
                            &m_wbufferReadBytes,
                            &m_wbufferWriteBytes,
                            0,
                            0,
                            m_wbufferThroughputMeasureWindow);

        // // Queue WCache Throughput and Usage Log.
        // if (m_enableQueueWCacheTracing)
        // {
        //     // Usage
        //     AsciiTraceHelper ascii_usage;
        //     std::stringstream traceFname_usage;
        //     traceFname_usage << "queue-wcache-usage-" << m_simName << ".csv";
        //     Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
        //     *stream_usage->GetStream() << "time,port,pri,queue,wcache" << std::endl;
        //     for (uint32_t port = 0; port < m_hubDevices.GetN(); port++)
        //     {
        //         // Queue Sram Throughput and Usage Log.
        //         // Throughput
        //         AsciiTraceHelper ascii_th_read;
        //         std::stringstream traceFnameth_read;
        //         traceFnameth_read << "queue-wcache-read-throughput-" << m_simName << "-p" << port << ".csv";
        //         Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
        //         *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

        //         // Queue Sram Throughput and Usage Log.
        //         // Throughput
        //         AsciiTraceHelper ascii_th_write;
        //         std::stringstream traceFnameth_write;
        //         traceFnameth_write << "queue-wcache-write-throughput-" << m_simName << "-p" << port << ".csv";
        //         Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
        //         *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
        //         for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
        //         {
        //             for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
        //             {
        //                 Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
        //                                     &TraceQueueBufferThroughput,
        //                                     streamth_read,
        //                                     &m_qWCacheReadBytes[port][pri][qId],
        //                                     0,
        //                                     pri,
        //                                     qId,
        //                                     m_queueWCacheMeasureWindow);

        //                 Simulator::Schedule(m_startTime + m_queueWCacheMeasureWindow,
        //                                     &TraceQueueBufferThroughput,
        //                                     streamth_write,
        //                                     &m_qWCacheWriteBytes[port][pri][qId],
        //                                     0,
        //                                     pri,
        //                                     qId,
        //                                     m_queueWCacheMeasureWindow);
        //             }
        //         }
        //     }
        //     contiguous->TraceConnectWithoutContext(
        //         "WCacheReadComplete",
        //         MakeBoundCallback(&TraceWCacheBufferUsage, stream_usage, &m_qWCacheLength, PacketRead));
        //     offChipBuffer->TraceConnectWithoutContext(
        //         "WCacheWriteComplete",
        //         MakeBoundCallback(&TraceWCacheBufferUsage, stream_usage, &m_qWCacheLength, PacketWrite));
        //     contiguous->TraceConnectWithoutContext(
        //         "DramWriteComplete",
        //         MakeBoundCallback(&TraceWCacheBufferUsage, stream_usage, &m_qWCacheLength, PacketReadWCache));
        // }
    }

    if (m_enableHbmThroughputTracing)
    {
        AsciiTraceHelper ascii;
        m_hbmReadBytes = 0;
        m_hbmWriteBytes = 0;
        std::stringstream traceFname;
        traceFname << "hbm-throughput-" << m_simName << ".csv";
        Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
        *stream->GetStream() << "start,end,read_rate,write_rate" << std::endl;
        
        offChipBuffer->TraceConnectWithoutContext(
            "DramReadComplete",
            MakeBoundCallback(&TraceDramRwComplete, &m_hbmReadBytes));
        offChipBuffer->TraceConnectWithoutContext(
            "DramWriteComplete",
            MakeBoundCallback(&TraceDramRwComplete, &m_hbmWriteBytes));
        Simulator::Schedule(m_startTime + m_hbmThroughputMeasureWindow,
                            &TraceThroughput,
                            stream,
                            &m_hbmReadBytes,
                            &m_hbmWriteBytes,
                            0,
                            0,
                            m_hbmThroughputMeasureWindow);

    //     // Queue Sram Throughput and Usage Log.
    //     if (m_enableQueueHbmTracing)
    //     {
    //         // Usage
    //         AsciiTraceHelper ascii_usage;
    //         std::stringstream traceFname_usage;
    //         traceFname_usage << "queue-hbm-usage-" << m_simName << ".csv";
    //         Ptr<OutputStreamWrapper> stream_usage = ascii_usage.CreateFileStream(traceFname_usage.str());
    //         *stream_usage->GetStream() << "time,port,pri,queue,hbm actual used,hbm allocated,utilization" << std::endl;
    //         for (uint32_t port = 0; port < m_hubDevices.GetN(); port++)
    //         {
    //             // Throughput
    //             AsciiTraceHelper ascii_th_read;
    //             std::stringstream traceFnameth_read;
    //             traceFnameth_read << "queue-hbm-read-throughput-" << m_simName << "-p" << port << ".csv";
    //             Ptr<OutputStreamWrapper> streamth_read = ascii_th_read.CreateFileStream(traceFnameth_read.str());
    //             *streamth_read->GetStream() << "start,end,pri,queue,read_rate" << std::endl;

    //             // Throughput
    //             AsciiTraceHelper ascii_th_write;
    //             std::stringstream traceFnameth_write;
    //             traceFnameth_write << "queue-hbm-write-throughput-" << m_simName << "-p" << port << ".csv";
    //             Ptr<OutputStreamWrapper> streamth_write = ascii_th_write.CreateFileStream(traceFnameth_write.str());
    //             *streamth_write->GetStream() << "start,end,pri,queue,send_rate" << std::endl;
    //             for (uint32_t pri = 0; pri < mmu->GetNPriorities(); pri++)
    //             {
    //                 for (uint32_t qId = 0; qId < mmu->GetNQueues(); qId++)
    //                 {
    //                     Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
    //                                         &TraceQueueBufferThroughput,
    //                                         streamth_read,
    //                                         &m_qHbmReadBytes[port][pri][qId],
    //                                         0,
    //                                         pri,
    //                                         qId,
    //                                         m_queueHbmMeasureWindow);

    //                     Simulator::Schedule(m_startTime + m_queueHbmMeasureWindow,
    //                                         &TraceQueueBufferThroughput,
    //                                         streamth_write,
    //                                         &m_qHbmWriteBytes[port][pri][qId],
    //                                         0,
    //                                         pri,
    //                                         qId,
    //                                         m_queueHbmMeasureWindow);
    //                 }
    //             }
    //         }
    //         contiguous->TraceConnectWithoutContext(
    //             "DramReadComplete",
    //             MakeBoundCallback(&TraceHbmBufferUsage, stream_usage, &m_qHbmLength, PacketRead));
    //         contiguous->TraceConnectWithoutContext(
    //             "DramWriteComplete",
    //             MakeBoundCallback(&TraceHbmBufferUsage, stream_usage, &m_qHbmLength, PacketWrite));
    //     }
    // }

//     if (m_enablePacketTracing) {
//         AsciiTraceHelper ascii;
//         std::stringstream traceFname;
//         traceFname << "packet-delay-" << m_simName << ".csv";
//         Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//         *stream->GetStream() << "time,packet id,read_start,read_end,read_latency,actualEnd,diff,actualDelay" << std::endl;
//         mmu->TraceConnectWithoutContext(
//             "PacketReadComplete",
//             MakeBoundCallback(&TracePacketReadComplete, stream));
//     }

//     if (m_enableSingleReqTracing) {
//         AsciiTraceHelper ascii;
//         std::stringstream traceFname;
//         traceFname << "packet-per-request-delay" << m_simName << ".csv";
//         Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//         *stream->GetStream() << "time,packet id,read start,per request delay" << std::endl;
//         mmu->TraceConnectWithoutContext(
//             "SingleReadRequestComplete",
//             MakeBoundCallback(&TraceSingleReadRequestComplete, stream));
//     }

//     if (m_enableDramRowBufferTracing) {
//         AsciiTraceHelper ascii;
//         std::stringstream traceFname;
//         traceFname << "dram-row-buffer-" << m_simName << ".csv";
//         Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
//         *stream->GetStream() <<
// "time,controller_id,row_buffer_read_miss,row_buffer_read_access,row_buffer_write_miss,row_buffer_write access,";
//         *stream->GetStream() << "read missrate,write missrate, total missrate" << std::endl;

//         Simulator::Schedule(m_startTime + m_dramMeasureWindow,
//                             &TraceDramRowBuffer,
//                             stream,
//                             mmu,
//                             m_dramMeasureWindow);
    }
}

void
StarSimBase::TracePort()
{
    NS_LOG_FUNCTION(this);
    Ptr<SwitchMmu> mmu = m_hub->GetObject<SwitchMmu>();

    if (m_enablePortThroughputTracing) {
        for (uint32_t pid = 0; pid < m_hubDevices.GetN(); pid++)
        {
            AsciiTraceHelper ascii;
            std::stringstream traceFname;
            traceFname << "port-throughput-" << m_simName << "-port" << pid << ".csv";
            Ptr<OutputStreamWrapper> stream = ascii.CreateFileStream(traceFname.str());
            *stream->GetStream() << "start,end,sendRate" << std::endl;

            mmu->TraceConnectWithoutContext(
                "PortSend",
                MakeBoundCallback(&TracePortTxComplete, &m_portSendBytes));

            Simulator::Schedule(m_startTime + m_portThroughputMeasureWindow,
                                &TracePortThroughput,
                                stream,
                                &m_portSendBytes[pid],
                                m_portThroughputMeasureWindow);
        }
    }
}

} // namespace hb

} // namespace ns3
