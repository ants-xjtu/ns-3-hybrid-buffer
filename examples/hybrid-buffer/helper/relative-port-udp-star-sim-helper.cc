#include "relative-port-udp-star-sim-helper.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>

#include "ns3/double.h"
#include "ns3/random-variable-stream.h"

namespace ns3
{

namespace hb
{

namespace
{

std::string
FormatFlowSize(uint64_t bytes)
{
    constexpr const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    uint32_t unitIndex = 0;
    while (value >= 1000.0 && unitIndex < std::size(units) - 1)
    {
        value /= 1000.0;
        ++unitIndex;
    }

    std::ostringstream stream;
    stream << std::fixed << std::setprecision(value < 10.0 ? 2 : value < 100.0 ? 1 : 0) << value
           << units[unitIndex];
    return stream.str();
}

} // namespace

RelativePortUdpStarSimHelper::RelativePortUdpStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_hasScenario(false),
      m_aggregateFlows(false),
      m_pktSize(0)
{
}

RelativePortUdpStarSimHelper::~RelativePortUdpStarSimHelper() = default;

void
RelativePortUdpStarSimHelper::SetScenario(const RelativePortTrafficScenario& scenario)
{
    m_scenario = scenario;
    m_hasScenario = true;
}

void
RelativePortUdpStarSimHelper::SetPktSize(uint32_t size)
{
    m_pktSize = size;
}

void
RelativePortUdpStarSimHelper::SetAggregateFlows(bool aggregate)
{
    m_aggregateFlows = aggregate;
}

void
RelativePortUdpStarSimHelper::CreateTraffic()
{
    NS_ABORT_MSG_IF(!m_hasScenario, "Relative-port traffic scenario must be set before CreateTraffic");
    NS_ABORT_MSG_IF(m_socketType != "udp", "RelativePortUdpStarSimHelper only supports UDP traffic");
    NS_ABORT_MSG_IF(m_scenario.numPorts != m_nHost,
                    "Scenario port count " << m_scenario.numPorts
                                           << " must match configured host count " << m_nHost);

    const uint32_t payload = m_pktSize ? m_pktSize : GetPayloadSize(m_socketType);
    const DataRate onRate = ConvertPhyRateToAppRate(m_routerRecvLinkCapacity);
    const std::string offTime = "ns3::ConstantRandomVariable[Constant=0]";
    std::vector<long double> targetBitsByDestination(m_scenario.numPorts, 0.0L);
    std::vector<std::map<int64_t, uint64_t>> binMaxBytesByDestination(m_scenario.numPorts);
    std::vector<std::vector<uint64_t>> aggregateFlowBytes(
        m_scenario.numPorts,
        std::vector<uint64_t>(m_scenario.numPorts, 0));

    for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            const auto& events = m_scenario.flows[src][dst].events;
            if (src == dst || events.empty())
            {
                continue;
            }

            for (const auto& event : events)
            {
                targetBitsByDestination[dst] += static_cast<long double>(event.bytes) * 8.0L;
                aggregateFlowBytes[src][dst] += event.bytes;
                if (!m_aggregateFlows)
                {
                    auto [maxBytesIt, inserted] =
                        binMaxBytesByDestination[dst].try_emplace(event.time.GetTimeStep(), event.bytes);
                    if (!inserted)
                    {
                        maxBytesIt->second = std::max(maxBytesIt->second, event.bytes);
                    }
                }
            }
        }
    }

    std::vector<uint64_t> aggregateMaxBytesByDestination(m_scenario.numPorts, 0);
    if (m_aggregateFlows)
    {
        for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
        {
            for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
            {
                aggregateMaxBytesByDestination[dst] =
                    std::max(aggregateMaxBytesByDestination[dst], aggregateFlowBytes[src][dst]);
            }
        }
    }

    const Time trafficStartTime = m_startTime;
    Time trafficStopTime = std::min(m_stopTime, m_scenario.lastEventTime);
    // A one-timestamp trace has no time span from which to draw a start time;
    // use the drain window in that case.
    if (trafficStopTime <= trafficStartTime)
    {
        trafficStopTime = m_stopTime;
    }
    NS_ABORT_MSG_IF(trafficStopTime <= trafficStartTime,
                    "Relative-port traffic time window must be positive");

    const Time trafficDuration = trafficStopTime - trafficStartTime;
    long double totalDestinationBits = 0.0L;
    uint32_t activeDestinationCount = 0;
    for (const long double targetBits : targetBitsByDestination)
    {
        if (targetBits > 0.0L)
        {
            totalDestinationBits += targetBits;
            ++activeDestinationCount;
        }
    }

    std::vector<Ptr<ExponentialRandomVariable>> destinationStartRvs(m_scenario.numPorts);
    std::vector<std::map<int64_t, Time>> binStartOffsets(m_scenario.numPorts);
    std::vector<Time> aggregateStartOffsets(m_scenario.numPorts, TimeStep(0));
    std::vector<bool> aggregateStartInitialized(m_scenario.numPorts, false);
    if (activeDestinationCount > 0)
    {
        // Keep the traffic-matrix arrival model: the average destination
        // demand divided by aggregate offered bit rate defines the exponential
        // mean. Per-bin mode samples one offset per destination/bin; aggregate
        // mode samples one offset per destination for its single flow per source.
        const long double averageDestinationBits = totalDestinationBits / activeDestinationCount;
        const long double aggregateTargetBitRate =
            totalDestinationBits / trafficDuration.GetSeconds();
        const double destinationStartMeanSeconds =
            static_cast<double>(averageDestinationBits / aggregateTargetBitRate);

        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (targetBitsByDestination[dst] == 0.0L)
            {
                continue;
            }

            destinationStartRvs[dst] = CreateObject<ExponentialRandomVariable>();
            destinationStartRvs[dst]->SetAttribute("Mean", DoubleValue(destinationStartMeanSeconds));
            destinationStartRvs[dst]->SetStream(dst);
        }
    }

    std::vector<uint64_t> flowSizes;
    flowSizes.reserve(m_scenario.numPorts * m_scenario.numPorts);
    for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (src == dst)
            {
                continue;
            }
            if (m_aggregateFlows)
            {
                if (aggregateFlowBytes[src][dst] > 0)
                {
                    flowSizes.push_back(aggregateFlowBytes[src][dst]);
                }
                continue;
            }
            for (const auto& event : m_scenario.flows[src][dst].events)
            {
                flowSizes.push_back(event.bytes);
            }
        }
    }
    std::sort(flowSizes.begin(), flowSizes.end());
    NS_ABORT_MSG_IF(flowSizes.empty(), "Relative-port traffic scenario contains no flow sizes");

    long double totalFlowBytes = 0.0L;
    for (const uint64_t flowSize : flowSizes)
    {
        totalFlowBytes += flowSize;
    }
    const long double averageFlowSize = totalFlowBytes / flowSizes.size();
    const size_t p99Index = (99 * flowSizes.size() + 99) / 100 - 1;
    const uint64_t p99FlowSize = flowSizes[p99Index];
    std::cout << "[traffic-flow-size-summary] aggregate=" << m_aggregateFlows
              << " flow_count=" << flowSizes.size()
              << " avg_flow_size=" << static_cast<double>(averageFlowSize) << "B"
              << " p99_flow_size=" << p99FlowSize << "B" << std::endl;
    for (size_t index = 0; index < flowSizes.size(); ++index)
    {
        const double cdfPercent = 100.0 * static_cast<double>(index + 1) / flowSizes.size();
        std::cout << "[traffic-flow-size-cdf] flow_size=" << flowSizes[index]
                  << "B cdf=" << cdfPercent << "%" << std::endl;
    }

    std::ofstream flowCsv;
    std::ofstream flowSizeCdfCsv;
    std::ofstream flowSizeSummaryCsv;
    if (!m_outputDir.empty())
    {
        std::filesystem::create_directories(m_outputDir);
        const std::filesystem::path flowCsvPath =
            std::filesystem::path(m_outputDir) / "generated-traffic-flows.csv";
        const std::filesystem::path flowSizeCdfCsvPath =
            std::filesystem::path(m_outputDir) / "generated-traffic-flow-size-cdf.csv";
        const std::filesystem::path flowSizeSummaryCsvPath =
            std::filesystem::path(m_outputDir) / "generated-traffic-flow-size-summary.csv";
        flowCsv.open(flowCsvPath);
        flowSizeCdfCsv.open(flowSizeCdfCsvPath);
        flowSizeSummaryCsv.open(flowSizeSummaryCsvPath);
        NS_ABORT_MSG_IF(!flowCsv.is_open(), "Failed to open " << flowCsvPath);
        NS_ABORT_MSG_IF(!flowSizeCdfCsv.is_open(), "Failed to open " << flowSizeCdfCsvPath);
        NS_ABORT_MSG_IF(!flowSizeSummaryCsv.is_open(),
                        "Failed to open " << flowSizeSummaryCsvPath);
        flowCsv << "src_port,dst_port,start_time_us,flow_size_bytes,pkt_size_bytes,mtu_size_bytes\n";
        flowSizeCdfCsv << "flow_size_bytes,cdf_percent\n";
        for (size_t index = 0; index < flowSizes.size(); ++index)
        {
            const double cdfPercent = 100.0 * static_cast<double>(index + 1) / flowSizes.size();
            flowSizeCdfCsv << flowSizes[index] << ',' << cdfPercent << '\n';
        }
        flowSizeSummaryCsv << "flow_count,avg_flow_size_bytes,p99_flow_size_bytes\n";
        flowSizeSummaryCsv << flowSizes.size() << ',' << static_cast<double>(averageFlowSize) << ','
                           << p99FlowSize << '\n';
    }

    const auto installFlow = [&](uint32_t src, uint32_t dst, Time startTime, uint64_t bytes) {
        NS_ABORT_MSG_IF(startTime >= m_stopTime,
                        "Relative-port flow starts after simulation stop time");
        const std::string onTime =
            "ns3::ConstantRandomVariable[Constant=" +
            std::to_string((m_stopTime - startTime).GetSeconds()) + "]";
        std::cout << "[traffic-flow] aggregate=" << m_aggregateFlows << " src_port=" << src
                  << " dst_port=" << dst << " start_time=" << startTime.GetMicroSeconds() << "us"
                  << " flow_size=" << FormatFlowSize(bytes) << " pkt_size=" << payload << "B"
                  << " mtu_size=" << m_mtu_bytes << "B" << std::endl;
        if (flowCsv.is_open())
        {
            flowCsv << src << "," << dst << "," << startTime.GetMicroSeconds() << "," << bytes << ","
                    << payload << "," << m_mtu_bytes << "\n";
        }
        AddFlow(src,
                dst,
                startTime,
                m_stopTime,
                m_routerRecvLinkCapacity,
                bytes,
                onTime,
                offTime,
                payload);
    };

    for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
    {
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (src == dst)
            {
                continue;
            }

            if (m_aggregateFlows)
            {
                const uint64_t bytes = aggregateFlowBytes[src][dst];
                if (bytes == 0)
                {
                    continue;
                }
                if (!aggregateStartInitialized[dst])
                {
                    const Time flowDuration =
                        Seconds(static_cast<double>(aggregateMaxBytesByDestination[dst] * 8) /
                                static_cast<double>(onRate.GetBitRate()));
                    const Time maximumStartOffset = m_stopTime - trafficStartTime - flowDuration;
                    if (maximumStartOffset > TimeStep(0))
                    {
                        destinationStartRvs[dst]->SetAttribute(
                            "Bound", DoubleValue(maximumStartOffset.GetSeconds()));
                        aggregateStartOffsets[dst] = Seconds(destinationStartRvs[dst]->GetValue());
                    }
                    aggregateStartInitialized[dst] = true;
                }
                installFlow(src, dst, trafficStartTime + aggregateStartOffsets[dst], bytes);
                continue;
            }

            // Preserve the trace time series: each nonzero CSV bin is a
            // separate finite flow. All sources targeting one destination in
            // the same bin share a sampled offset; different bins resample it.
            for (const auto& event : m_scenario.flows[src][dst].events)
            {
                const int64_t binTime = event.time.GetTimeStep();
                auto [offsetIt, inserted] = binStartOffsets[dst].try_emplace(binTime, TimeStep(0));
                if (inserted)
                {
                    const Time flowDuration =
                        Seconds(static_cast<double>(binMaxBytesByDestination[dst].at(binTime) * 8) /
                                static_cast<double>(onRate.GetBitRate()));
                    const Time maximumStartOffset = m_stopTime - event.time - flowDuration;
                    if (maximumStartOffset > TimeStep(0))
                    {
                        destinationStartRvs[dst]->SetAttribute(
                            "Bound", DoubleValue(maximumStartOffset.GetSeconds()));
                        offsetIt->second = Seconds(destinationStartRvs[dst]->GetValue());
                    }
                }

                installFlow(src, dst, event.time + offsetIt->second, event.bytes);
            }
        }
    }

    StarSimHelper::CreateTraffic();
}

void
RelativePortUdpStarSimHelper::SetupRouterPacketFilter()
{
    Ptr<TrafficControlLayer> tc = m_router->GetObject<TrafficControlLayer>();
    // Install packet filters for each output port
    for (uint32_t i = 0; i < m_nHost; i++)
    {
        Ptr<QueueDisc> rootQdisc = tc->GetRootQueueDiscOnDevice(m_routerDevices.Get(i));
        // root classify rule: one flow goto hp, another goto lp
        Ptr<FiveTuplePacketFilter> rootFilter = CreateObject<FiveTuplePacketFilter>();
        for (uint32_t dport = 0; dport <= 65535; dport++) {
            rootFilter->AddClassifyRule(UdpL4Protocol::PROT_NUMBER,
                                        Ipv4Address::GetZero(),
                                        Ipv4Address::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        Ipv4Mask::GetZero(),
                                        0,
                                        0xffff,
                                        dport,
                                        dport,
                                        dport % 8);
        }
        rootQdisc->AddPacketFilter(rootFilter);
    }
}

} // namespace hb

} // namespace ns3
