#include "ai-workload-star-sim-helper.h"

#include "../applications/ai-workload-tracker.h"

#include "ns3/internet-stack-helper.h"
#include "ns3/qbb-point-to-point-helper.h"
#include "ns3/rdma-driver.h"
#include "ns3/rdma-hw.h"

#include <limits>
#include <sstream>

namespace ns3
{
namespace hb
{

NS_LOG_COMPONENT_DEFINE("AiWorkloadStarSimHelper");

namespace
{

constexpr uint8_t RDMA_ACK_PROTOCOL = 0xFC;
constexpr uint8_t RDMA_NACK_PROTOCOL = 0xFD;

} // namespace

AiWorkloadStarSimHelper::AiWorkloadStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_enableAiWorkload(false),
      m_rdmaInitialRate(DataRate("0bps")),
      m_rdmaWindow(0),
      m_rdmaDefaultPg(0),
      m_rdmaDefaultBaseRtt(TimeStep(0)),
      m_rdmaDefaultStopTime(TimeStep(0)),
      m_rdmaFctTraceStream(nullptr)
{
}

AiWorkloadStarSimHelper::~AiWorkloadStarSimHelper() = default;

void
AiWorkloadStarSimHelper::SetAiWorkloadConfig(const AiWorkloadConfig& config)
{
    NS_LOG_FUNCTION(this);
    m_aiWorkloadHelper.SetConfig(config);
    m_enableAiWorkload = true;
}

void
AiWorkloadStarSimHelper::SetAiWorkloadScenario(const AiWorkloadScenario& scenario)
{
    NS_LOG_FUNCTION(this);
    m_aiWorkloadHelper.SetScenario(scenario);
    m_enableAiWorkload = true;
}

void
AiWorkloadStarSimHelper::SetAiWorkloadJctOutputFile(const std::string& path)
{
    NS_LOG_FUNCTION(this << path);
    m_aiWorkloadHelper.SetJctOutputFile(ResolveOutputPath(path));
}

void
AiWorkloadStarSimHelper::SetRdmaWindow(uint32_t windowBytes)
{
    NS_LOG_FUNCTION(this << windowBytes);
    m_rdmaWindow = windowBytes;
}

void
AiWorkloadStarSimHelper::SetRdmaInitialRate(const DataRate& initialRate)
{
    NS_LOG_FUNCTION(this << initialRate);
    m_rdmaInitialRate = initialRate;
}

uint32_t
AiWorkloadStarSimHelper::ResolveRdmaWindow(uint64_t requestedWindowBytes)
{
    const uint64_t resolved = requestedWindowBytes == 0 ? GetBdp() : requestedWindowBytes;
    NS_ABORT_MSG_IF(resolved > std::numeric_limits<uint32_t>::max(),
                    "RDMA window exceeds uint32_t range: " << resolved);
    return static_cast<uint32_t>(resolved);
}

uint32_t
AiWorkloadStarSimHelper::GetResolvedRdmaWindowForTest(uint64_t requestedWindowBytes)
{
    return ResolveRdmaWindow(requestedWindowBytes);
}

void
AiWorkloadStarSimHelper::InstallRdmaHostStack()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t i = 0; i < m_host.GetN(); ++i)
    {
        Ptr<Node> host = m_host.Get(i);
        if (host->GetObject<RdmaDriver>() != nullptr)
        {
            continue;
        }

        bool hasQbbNic = false;
        for (uint32_t devIndex = 0; devIndex < host->GetNDevices(); ++devIndex)
        {
            if (DynamicCast<QbbNetDevice>(host->GetDevice(devIndex)) != nullptr)
            {
                hasQbbNic = true;
                break;
            }
        }

        NS_ABORT_MSG_IF(!hasQbbNic,
                        "AiWorkloadStarSimHelper::InstallRdmaHostStack: host node "
                            << i << " has no QbbNetDevice");

        Ptr<RdmaHw> rdmaHw = CreateObject<RdmaHw>();
        rdmaHw->SetAttribute("L2AckInterval", UintegerValue(1));
        if (m_rdmaInitialRate.GetBitRate() > 0)
        {
            rdmaHw->SetAttribute("InitialRate", DataRateValue(m_rdmaInitialRate));
        }

        Ptr<RdmaDriver> rdmaDriver = CreateObject<RdmaDriver>();
        rdmaDriver->SetNode(host);
        rdmaDriver->SetRdmaHw(rdmaHw);
        host->AggregateObject(rdmaHw);
        host->AggregateObject(rdmaDriver);
        rdmaDriver->Init();
    }
}

void
AiWorkloadStarSimHelper::CreateTopology()
{
    NS_LOG_FUNCTION(this);

    m_router = CreateObject<Node>();
    m_host.Create(m_nHost);

    QbbPointToPointHelper edgeLinkHelper;
    edgeLinkHelper.SetQueue("ns3::DropTailQueue<Packet>",
                            "MaxSize",
                            QueueSizeValue(QueueSize("2p")));
    edgeLinkHelper.SetChannelAttribute("Delay", TimeValue(m_linkDelay));
    edgeLinkHelper.SetQbbDeviceAttribute("DataRate", DataRateValue(m_routerRecvLinkCapacity));
    edgeLinkHelper.SetQbbDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));
    edgeLinkHelper.SetPointToPointDeviceAttribute("DataRate", DataRateValue(m_routerSendLinkCapacity));
    edgeLinkHelper.SetPointToPointDeviceAttribute("Mtu", UintegerValue(m_mtu_bytes));

    for (uint32_t port = 0; port < m_nHost; ++port)
    {
        NetDeviceContainer nd = edgeLinkHelper.Install(m_router, m_host.Get(port));
        NS_ASSERT_MSG(DynamicCast<PointToPointNetDevice>(nd.Get(0)) != nullptr,
                      "Switch endpoint must be PointToPointNetDevice");
        NS_ASSERT_MSG(DynamicCast<QbbNetDevice>(nd.Get(1)) != nullptr,
                      "Host endpoint must be QbbNetDevice");
        m_routerDevices.Add(nd.Get(0));
        m_hostDevices.Add(nd.Get(1));
    }

    InternetStackHelper stackHelper;
    stackHelper.Install(m_router);
    stackHelper.Install(m_host);
    InstallRdmaHostStack();

    Ipv4AddressHelper addrHelper("10.1.1.0", "255.255.255.0");
    for (uint32_t i = 0; i < m_host.GetN(); ++i)
    {
        m_routerInterfaces.Add(addrHelper.Assign(m_routerDevices.Get(i)));
        m_hostInterfaces.Add(addrHelper.Assign(m_hostDevices.Get(i)));
        addrHelper.NewNetwork();
    }
}

void
AiWorkloadStarSimHelper::PopulateRdmaRoutingTables()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t srcHostId = 0; srcHostId < m_host.GetN(); ++srcHostId)
    {
        Ptr<Node> srcNode = m_host.Get(srcHostId);
        Ptr<RdmaHw> rdmaHw = srcNode->GetObject<RdmaHw>();
        if (rdmaHw == nullptr)
        {
            continue;
        }

        int32_t rdmaNicIndex = -1;
        for (uint32_t devIndex = 0; devIndex < srcNode->GetNDevices(); ++devIndex)
        {
            if (DynamicCast<QbbNetDevice>(srcNode->GetDevice(devIndex)) != nullptr)
            {
                rdmaNicIndex = static_cast<int32_t>(devIndex);
                break;
            }
        }

        NS_ABORT_MSG_IF(rdmaNicIndex < 0,
                        "AiWorkloadStarSimHelper::PopulateRdmaRoutingTables: host node "
                            << srcHostId << " has no QbbNetDevice");

        rdmaHw->ClearTable();
        for (uint32_t dstHostId = 0; dstHostId < m_host.GetN(); ++dstHostId)
        {
            if (dstHostId == srcHostId)
            {
                continue;
            }

            Ipv4Address dstAddress = m_hostInterfaces.GetAddress(dstHostId);
            rdmaHw->AddTableEntry(dstAddress, static_cast<uint32_t>(rdmaNicIndex));
        }
    }
}

void
AiWorkloadStarSimHelper::PopulateRoutingTables()
{
    NS_LOG_FUNCTION(this);
    SimHelper::PopulateRoutingTables();
    PopulateRdmaRoutingTables();
}

void
AiWorkloadStarSimHelper::SetupHostQueueDisc()
{
    NS_LOG_FUNCTION(this);

    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::FifoQueueDisc",
                              "MaxSize",
                              QueueSizeValue(QueueSize(QueueSizeUnit::BYTES, 1500 << 10)));

    for (uint32_t i = 0; i < m_host.GetN(); ++i)
    {
        Ptr<NetDevice> dev = m_hostDevices.Get(i);
        Ptr<TrafficControlLayer> tc = m_host.Get(i)->GetObject<TrafficControlLayer>();
        if (tc->GetRootQueueDiscOnDevice(dev) != nullptr)
        {
            tc->DeleteRootQueueDiscOnDevice(dev);
        }
        tcHelper.Install(dev);
    }
}

void
AiWorkloadStarSimHelper::SetupRouterQueueDisc()
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    for (uint32_t i = 0; i < m_nHost; ++i)
    {
        Ptr<NetDevice> dev = m_routerDevices.Get(i);
        if (tc->GetRootQueueDiscOnDevice(dev) != nullptr)
        {
            tc->DeleteRootQueueDiscOnDevice(dev);
        }
    }

    TrafficControlHelper tcHelper;
    tcHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
    QueueDiscContainer rootQdiscs = tcHelper.Install(m_routerDevices);

    m_routerQdiscFactory.Set("MaxSize",
                             QueueSizeValue(
                                 QueueSize(QueueSizeUnit::BYTES, m_routerConfig.egressBufferSize)));

    for (uint32_t i = 0; i < m_nHost; ++i)
    {
        Ptr<PrioQueueDisc> rootQdisc = rootQdiscs.Get(i)->GetObject<PrioQueueDisc>();
        NS_ASSERT_MSG(rootQdisc, "AiWorkloadStarSimHelper: can not get root qdisc");
        rootQdisc->SetLayerId(QueueDisc::priority);
        rootQdisc->SetMaxSize(QueueSize(QueueSizeUnit::BYTES, m_routerConfig.egressBufferSize));

        for (uint32_t prio = 0; prio < TrafficManager::MAX_TC_NUM; ++prio)
        {
            Ptr<OutputQueueDisc> leafQdisc = m_routerQdiscFactory.Create<OutputQueueDisc>();
            leafQdisc->SetLayerId(QueueDisc::fifo);
            NS_ASSERT_MSG(leafQdisc, "AiWorkloadStarSimHelper: cannot create leaf qdisc");
            Ptr<QueueDiscClass> leafCls = CreateObject<QueueDiscClass>();
            leafCls->SetQueueDisc(leafQdisc);
            rootQdisc->AddQueueDiscClass(leafCls);
        }
    }
}

void
AiWorkloadStarSimHelper::TraceRdmaFlowCompletion(Ptr<RdmaQueuePair> qp)
{
    NS_LOG_FUNCTION(this << qp);

    if (m_rdmaFctTraceStream == nullptr || qp == nullptr)
    {
        return;
    }

    const uint64_t completionNs = Simulator::Now().GetNanoSeconds();
    const uint64_t startNs = qp->startTime.GetNanoSeconds();
    const uint64_t fctNs = completionNs >= startNs ? completionNs - startNs : 0;

    *m_rdmaFctTraceStream->GetStream() << completionNs << "," << startNs << "," << qp->sip << ","
                                      << qp->dip << "," << qp->sport << "," << qp->dport << ","
                                      << qp->m_pg << "," << qp->m_size << "," << fctNs
                                      << std::endl;
}

void
AiWorkloadStarSimHelper::EnsureRdmaFctTracing()
{
    if (m_rdmaFctTraceConnected.size() != m_host.GetN())
    {
        m_rdmaFctTraceConnected.assign(m_host.GetN(), false);
    }
    if (m_aiWorkloadTraceConnected.size() != m_host.GetN())
    {
        m_aiWorkloadTraceConnected.assign(m_host.GetN(), false);
    }

    if (m_rdmaFctTraceStream == nullptr)
    {
        AsciiTraceHelper ascii;
        std::stringstream traceName;
        traceName << "rdma-fct-" << m_simName << ".csv";
        m_rdmaFctTraceStream = ascii.CreateFileStream(ResolveOutputPath(traceName.str()));
        *m_rdmaFctTraceStream->GetStream()
            << "completion_time_ns,start_time_ns,src_ip,dst_ip,src_port,dst_port,pg,size_bytes,fct_ns"
            << std::endl;
    }

    for (uint32_t hostId = 0; hostId < m_host.GetN(); ++hostId)
    {
        Ptr<RdmaDriver> rdmaDriver = m_host.Get(hostId)->GetObject<RdmaDriver>();
        if (rdmaDriver == nullptr)
        {
            NS_FATAL_ERROR("Missing RdmaDriver on source node " << hostId);
        }

        if (!m_rdmaFctTraceConnected[hostId])
        {
            const bool connected =
                rdmaDriver->TraceConnectWithoutContext("QpComplete",
                                                       MakeCallback(&AiWorkloadStarSimHelper::TraceRdmaFlowCompletion,
                                                                    this));
            if (!connected)
            {
                NS_FATAL_ERROR("Failed to connect RDMA QpComplete trace on source node "
                               << hostId);
            }
            m_rdmaFctTraceConnected[hostId] = true;
        }

        if (m_enableAiWorkload && !m_aiWorkloadTraceConnected[hostId])
        {
            const bool connected =
                rdmaDriver->TraceConnectWithoutContext("QpComplete",
                                                       MakeCallback(&WorkloadTracker::OnFlowComplete,
                                                                    &WorkloadTracker::GetInstance()));
            if (!connected)
            {
                NS_FATAL_ERROR("Failed to connect AI workload QpComplete trace on source node "
                               << hostId);
            }
            m_aiWorkloadTraceConnected[hostId] = true;
        }
    }
}

void
AiWorkloadStarSimHelper::CreateTraffic()
{
    NS_LOG_FUNCTION(this);

    NS_ABORT_MSG_IF(!m_enableAiWorkload || !m_aiWorkloadHelper.HasWorkload(),
                    "AI workload must be configured before CreateTraffic");

    m_rdmaDefaultPg = 0;
    m_rdmaDefaultBaseRtt = GetRtt();
    m_rdmaDefaultStopTime = m_stopTime;
    EnsureRdmaFctTracing();

    AiWorkloadTopologyContext context;
    context.allNodes = m_host;
    context.addresses.reserve(m_hostInterfaces.GetN());
    for (uint32_t i = 0; i < m_hostInterfaces.GetN(); ++i)
    {
        context.addresses.push_back(m_hostInterfaces.GetAddress(i));
        context.sportMap[i] = 20000;
        context.dportMap[i] = 30000;
    }
    context.simName = m_simName;
    context.pg = m_rdmaDefaultPg;
    context.window = ResolveRdmaWindow(m_rdmaWindow);
    context.rtt = m_rdmaDefaultBaseRtt.GetNanoSeconds();
    context.stopTime = m_rdmaDefaultStopTime;

    m_aiWorkloadHelper.Install(context);
}

void
AiWorkloadStarSimHelper::SetupRouterPacketFilter()
{
    NS_LOG_FUNCTION(this);

    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    for (uint32_t i = 0; i < m_nHost; ++i)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                    Ipv4Address::GetAny(),
                                    Ipv4Address::GetAny(),
                                    Ipv4Mask::GetZero(),
                                    Ipv4Mask::GetZero(),
                                    0,
                                    0xffff,
                                    0,
                                    0xffff,
                                    2);
        rootFilter->AddClassifyRule(RDMA_ACK_PROTOCOL,
                                    Ipv4Address::GetAny(),
                                    Ipv4Address::GetAny(),
                                    Ipv4Mask::GetZero(),
                                    Ipv4Mask::GetZero(),
                                    0,
                                    0xffff,
                                    0,
                                    0xffff,
                                    2);
        rootFilter->AddClassifyRule(RDMA_NACK_PROTOCOL,
                                    Ipv4Address::GetAny(),
                                    Ipv4Address::GetAny(),
                                    Ipv4Mask::GetZero(),
                                    Ipv4Mask::GetZero(),
                                    0,
                                    0xffff,
                                    0,
                                    0xffff,
                                    2);
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

} // namespace hb
} // namespace ns3
