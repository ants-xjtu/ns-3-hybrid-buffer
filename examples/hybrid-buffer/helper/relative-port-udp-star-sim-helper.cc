#include "relative-port-udp-star-sim-helper.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <tuple>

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

struct LoadAwareFlow
{
    uint32_t src;
    uint32_t eventIndex;
    Time baseTime;
    uint64_t bytes;
};

template <typename T>
void
ShuffleWithRng(std::vector<T>& values, Ptr<UniformRandomVariable> randomVariable)
{
    for (std::size_t index = values.size(); index > 1; --index)
    {
        const uint32_t swapIndex = randomVariable->GetInteger(0, static_cast<uint32_t>(index - 1));
        std::swap(values[index - 1], values[swapIndex]);
    }
}

} // namespace

RelativePortUdpStarSimHelper::RelativePortUdpStarSimHelper(std::string simName, Time start, Time stop)
    : StarSimHelper(simName, start, stop),
      m_hasScenario(false),
      m_aggregateFlows(false),
      m_randomizeFlowStartTimes(true),
      m_loadAwareFlowStartTimes(false),
      m_loadAwareIncastFlowStartTimes(false),
      m_flowStartMean(TimeStep(0)),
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
RelativePortUdpStarSimHelper::SetRandomizeFlowStartTimes(bool randomize)
{
    m_randomizeFlowStartTimes = randomize;
}

void
RelativePortUdpStarSimHelper::SetLoadAwareFlowStartTimes(bool loadAware)
{
    m_loadAwareFlowStartTimes = loadAware;
    if (loadAware)
    {
        m_loadAwareIncastFlowStartTimes = false;
    }
}

void
RelativePortUdpStarSimHelper::SetLoadAwareIncastFlowStartTimes(bool loadAwareIncast)
{
    m_loadAwareIncastFlowStartTimes = loadAwareIncast;
    if (loadAwareIncast)
    {
        m_loadAwareFlowStartTimes = false;
    }
}

void
RelativePortUdpStarSimHelper::SetFlowStartMean(Time mean)
{
    NS_ABORT_MSG_IF(mean < TimeStep(0), "Flow start mean must be non-negative");
    m_flowStartMean = mean;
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
    std::vector<std::vector<LoadAwareFlow>> loadAwareFlowsByDestination;
    std::vector<std::vector<Time>> loadAwareAggregateOffsets;
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Time> loadAwareEventOffsets;
    if (m_loadAwareFlowStartTimes)
    {
        loadAwareFlowsByDestination.resize(m_scenario.numPorts);
        loadAwareAggregateOffsets.assign(m_scenario.numPorts,
                                         std::vector<Time>(m_scenario.numPorts, TimeStep(0)));
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            auto& flows = loadAwareFlowsByDestination[dst];
            for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
            {
                if (src == dst)
                {
                    continue;
                }
                if (m_aggregateFlows)
                {
                    const uint64_t bytes = aggregateFlowBytes[src][dst];
                    if (bytes > 0)
                    {
                        flows.push_back({src, 0, trafficStartTime, bytes});
                    }
                }
                else
                {
                    const auto& events = m_scenario.flows[src][dst].events;
                    for (uint32_t eventIndex = 0; eventIndex < events.size(); ++eventIndex)
                    {
                        flows.push_back(
                            {src, eventIndex, events[eventIndex].time, events[eventIndex].bytes});
                    }
                }
            }
            if (!m_aggregateFlows)
            {
                std::stable_sort(flows.begin(),
                                 flows.end(),
                                 [](const LoadAwareFlow& left, const LoadAwareFlow& right) {
                                     return left.baseTime < right.baseTime;
                                 });
            }
        }
    }
    std::vector<Time> loadAwareIncastStartOffsets(m_scenario.numPorts, TimeStep(0));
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
    if (m_randomizeFlowStartTimes && !m_loadAwareIncastFlowStartTimes &&
        activeDestinationCount > 0)
    {
        // Keep the traffic-matrix arrival model: the average destination
        // demand divided by aggregate offered bit rate defines the exponential
        // mean. Per-bin mode samples one offset per destination/bin; aggregate
        // mode samples one offset per destination for its single flow per source.
        const long double averageDestinationBits = totalDestinationBits / activeDestinationCount;
        const long double aggregateTargetBitRate =
            totalDestinationBits / trafficDuration.GetSeconds();
        const double destinationStartMeanSeconds =
            m_flowStartMean > TimeStep(0)
                ? m_flowStartMean.GetSeconds()
                : static_cast<double>(averageDestinationBits / aggregateTargetBitRate);
        NS_ABORT_MSG_IF(destinationStartMeanSeconds <= 0.0,
                        "Flow start mean must be positive in random mode");

        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (targetBitsByDestination[dst] == 0.0L)
            {
                continue;
            }

            destinationStartRvs[dst] = CreateObject<ExponentialRandomVariable>();
            destinationStartRvs[dst]->SetAttribute(
                "Mean", DoubleValue(destinationStartMeanSeconds));
            destinationStartRvs[dst]->SetStream(dst);
        }
    }

    if (m_loadAwareFlowStartTimes)
    {
        NS_ABORT_MSG_IF(m_flowStartMean <= TimeStep(0),
                        "Load-aware flow start idle budget must be positive");
    }

    if (m_loadAwareIncastFlowStartTimes)
    {
        const uint64_t outputBitRate = m_routerSendLinkCapacity.GetBitRate();
        NS_ABORT_MSG_IF(outputBitRate == 0,
                        "Load-aware incast requires a positive destination output rate");
        const Time availableWindow = trafficStopTime - trafficStartTime;

        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            if (targetBitsByDestination[dst] == 0.0L)
            {
                continue;
            }

            uint64_t maximumFlowBytes = 0;
            uint32_t destinationFlowCount = 0;
            for (uint32_t src = 0; src < m_scenario.numPorts; ++src)
            {
                if (src == dst)
                {
                    continue;
                }
                if (m_aggregateFlows)
                {
                    if (aggregateFlowBytes[src][dst] > 0)
                    {
                        ++destinationFlowCount;
                    }
                    maximumFlowBytes =
                        std::max(maximumFlowBytes, aggregateFlowBytes[src][dst]);
                }
                else
                {
                    for (const auto& event : m_scenario.flows[src][dst].events)
                    {
                        if (event.bytes > 0)
                        {
                            ++destinationFlowCount;
                        }
                        maximumFlowBytes = std::max(maximumFlowBytes, event.bytes);
                    }
                }
            }

            const Time maximumSingleFlowDuration =
                Seconds(static_cast<double>(maximumFlowBytes) * 8.0 /
                        static_cast<double>(onRate.GetBitRate()));
            NS_ABORT_MSG_IF(destinationFlowCount == 0,
                            "Load-aware incast destination must contain at least one flow");
            const Time batchDrainDuration =
                Seconds(static_cast<double>(targetBitsByDestination[dst]) /
                        static_cast<double>(outputBitRate));
            const Time reservedDuration =
                std::max(maximumSingleFlowDuration, batchDrainDuration);
            const Time maximumStartOffset =
                availableWindow - reservedDuration;
            NS_ABORT_MSG_IF(maximumStartOffset < TimeStep(0),
                            "Load-aware incast batch cannot drain within the trace traffic "
                            "window for dst "
                                << dst);

            if (maximumStartOffset > TimeStep(0))
            {
                constexpr double kIncastCompletionProbability = 0.95;
                auto offsetRv = CreateObject<ExponentialRandomVariable>();
                const double safeWindowSeconds = maximumStartOffset.GetSeconds();
                const double meanSeconds =
                    safeWindowSeconds /
                    (-std::log1p(-kIncastCompletionProbability));
                NS_ABORT_MSG_IF(!std::isfinite(meanSeconds) || meanSeconds <= 0.0,
                                "Load-aware incast flow start mean must be finite and positive");
                offsetRv->SetAttribute("Mean", DoubleValue(meanSeconds));
                offsetRv->SetAttribute("Bound", DoubleValue(maximumStartOffset.GetSeconds()));
                offsetRv->SetStream(dst);
                loadAwareIncastStartOffsets[dst] = Seconds(offsetRv->GetValue());
            }
        }
    }

    if (m_loadAwareFlowStartTimes)
    {
        for (uint32_t dst = 0; dst < m_scenario.numPorts; ++dst)
        {
            auto& flows = loadAwareFlowsByDestination[dst];
            if (flows.empty())
            {
                continue;
            }

            Ptr<UniformRandomVariable> orderingRv = CreateObject<UniformRandomVariable>();
            orderingRv->SetStream(static_cast<int64_t>(m_scenario.numPorts) + dst);
            if (m_aggregateFlows)
            {
                ShuffleWithRng(flows, orderingRv);
            }
            else
            {
                for (std::size_t groupStart = 0; groupStart < flows.size();)
                {
                    std::size_t groupEnd = groupStart + 1;
                    while (groupEnd < flows.size() &&
                           flows[groupEnd].baseTime == flows[groupStart].baseTime)
                    {
                        ++groupEnd;
                    }
                    if (groupEnd - groupStart > 1)
                    {
                        for (std::size_t index = groupEnd; index > groupStart + 1; --index)
                        {
                            const uint32_t swapIndex =
                                orderingRv->GetInteger(static_cast<uint32_t>(groupStart),
                                                       static_cast<uint32_t>(index - 1));
                            std::swap(flows[index - 1], flows[swapIndex]);
                        }
                    }
                    groupStart = groupEnd;
                }
            }

            const double gapMeanSeconds =
                m_flowStartMean.GetSeconds() / static_cast<double>(flows.size());
            Ptr<ExponentialRandomVariable> flowGapRv;
            if (gapMeanSeconds > 0.0)
            {
                flowGapRv = CreateObject<ExponentialRandomVariable>();
                flowGapRv->SetAttribute("Mean", DoubleValue(gapMeanSeconds));
                flowGapRv->SetStream(dst);
            }

            std::vector<Time> suffixMinOffsets(flows.size());
            for (std::size_t index = flows.size(); index-- > 0;)
            {
                const auto& flow = flows[index];
                const Time flowDuration = Seconds(static_cast<double>(flow.bytes) * 8.0 /
                                                  static_cast<double>(onRate.GetBitRate()));
                const Time maximumStartOffset = m_stopTime - flow.baseTime - flowDuration;
                NS_ABORT_MSG_IF(maximumStartOffset < TimeStep(0),
                                "Load-aware flow cannot finish before simulation stop for dst "
                                    << dst << " src " << flow.src);
                suffixMinOffsets[index] =
                    index + 1 < flows.size()
                        ? std::min(maximumStartOffset, suffixMinOffsets[index + 1])
                        : maximumStartOffset;
            }

            Time cumulativeOffset = TimeStep(0);
            for (std::size_t index = 0; index < flows.size(); ++index)
            {
                const Time maximumGap = suffixMinOffsets[index] - cumulativeOffset;
                NS_ABORT_MSG_IF(maximumGap < TimeStep(0),
                                "Load-aware flow offset exceeds a later flow's stop bound for dst "
                                    << dst);
                if (flowGapRv && maximumGap > TimeStep(0))
                {
                    flowGapRv->SetAttribute("Bound", DoubleValue(maximumGap.GetSeconds()));
                    cumulativeOffset += Seconds(flowGapRv->GetValue());
                }
                if (m_aggregateFlows)
                {
                    loadAwareAggregateOffsets[flows[index].src][dst] = cumulativeOffset;
                }
                else
                {
                    loadAwareEventOffsets[std::make_tuple(flows[index].src,
                                                          dst,
                                                          flows[index].eventIndex)] =
                        cumulativeOffset;
                }
            }
        }
    }
    std::ofstream flowCsv;
    if (!m_outputDir.empty())
    {
        std::filesystem::create_directories(m_outputDir);
        const std::filesystem::path flowCsvPath =
            std::filesystem::path(m_outputDir) / "generated-traffic-flows.csv";
        flowCsv.open(flowCsvPath);
        NS_ABORT_MSG_IF(!flowCsv.is_open(), "Failed to open " << flowCsvPath);
        flowCsv << "src_port,dst_port,start_time_us,flow_size_bytes,pkt_size_bytes,mtu_size_bytes\n";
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
                    if (m_randomizeFlowStartTimes && !m_loadAwareIncastFlowStartTimes &&
                        maximumStartOffset > TimeStep(0))
                    {
                        destinationStartRvs[dst]->SetAttribute(
                            "Bound", DoubleValue(maximumStartOffset.GetSeconds()));
                        aggregateStartOffsets[dst] = Seconds(destinationStartRvs[dst]->GetValue());
                    }
                    aggregateStartInitialized[dst] = true;
                }
                const Time startOffset =
                    m_loadAwareIncastFlowStartTimes
                        ? loadAwareIncastStartOffsets[dst]
                        : m_loadAwareFlowStartTimes ? loadAwareAggregateOffsets[src][dst]
                                                    : aggregateStartOffsets[dst];
                installFlow(src, dst, trafficStartTime + startOffset, bytes);
                continue;
            }

            // Preserve the trace time series: each nonzero CSV bin is a
            // separate finite flow. Legacy randomized mode shares an offset
            // for sources targeting one destination in the same bin.
            const auto& events = m_scenario.flows[src][dst].events;
            for (uint32_t eventIndex = 0; eventIndex < events.size(); ++eventIndex)
            {
                const auto& event = events[eventIndex];
                if (m_loadAwareIncastFlowStartTimes)
                {
                    installFlow(src,
                                dst,
                                trafficStartTime + loadAwareIncastStartOffsets[dst],
                                event.bytes);
                    continue;
                }
                if (m_loadAwareFlowStartTimes)
                {
                    const Time startOffset =
                        loadAwareEventOffsets.at(std::make_tuple(src, dst, eventIndex));
                    installFlow(src, dst, event.time + startOffset, event.bytes);
                    continue;
                }

                const int64_t binTime = event.time.GetTimeStep();
                auto [offsetIt, inserted] = binStartOffsets[dst].try_emplace(binTime, TimeStep(0));
                if (inserted)
                {
                    const Time flowDuration =
                        Seconds(static_cast<double>(binMaxBytesByDestination[dst].at(binTime) * 8) /
                                static_cast<double>(onRate.GetBitRate()));
                    const Time maximumStartOffset = m_stopTime - event.time - flowDuration;
                    if (m_randomizeFlowStartTimes && !m_loadAwareIncastFlowStartTimes &&
                        maximumStartOffset > TimeStep(0))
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
