#include "traffic-matrix-scenario.h"

#include "ns3/core-module.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace ns3
{

namespace hb
{

namespace
{

std::vector<std::string>
SplitWhitespace(const std::string& line)
{
    std::istringstream iss(line);
    std::vector<std::string> tokens;
    std::string token;
    while (iss >> token)
    {
        tokens.push_back(token);
    }
    return tokens;
}

bool
IsBlankLine(const std::string& line)
{
    return SplitWhitespace(line).empty();
}

[[noreturn]] void
FailParse(const std::string& filePath, uint32_t lineNumber, const std::string& message)
{
    NS_FATAL_ERROR(filePath << ":" << lineNumber << ": " << message);
}

double
ParseNonNegativeDouble(const std::string& token, const std::string& filePath, uint32_t lineNumber)
{
    try
    {
        size_t consumed = 0;
        const double value = std::stod(token, &consumed);
        if (consumed != token.size())
        {
            FailParse(filePath, lineNumber, "invalid numeric token '" + token + "'");
        }
        if (value < 0.0)
        {
            FailParse(filePath, lineNumber, "negative matrix value '" + token + "'");
        }
        return value;
    }
    catch (const std::exception&)
    {
        FailParse(filePath, lineNumber, "invalid numeric token '" + token + "'");
    }

    return 0.0;
}

uint32_t
ParsePositiveUint(const std::string& token,
                  const std::string& filePath,
                  uint32_t lineNumber,
                  const std::string& key)
{
    try
    {
        size_t consumed = 0;
        const unsigned long value = std::stoul(token, &consumed);
        if (consumed != token.size())
        {
            FailParse(filePath, lineNumber, "invalid value for " + key + ": '" + token + "'");
        }
        if (value == 0)
        {
            FailParse(filePath, lineNumber, key + " must be positive");
        }
        if (value > std::numeric_limits<uint32_t>::max())
        {
            FailParse(filePath, lineNumber, key + " exceeds uint32 range");
        }
        return static_cast<uint32_t>(value);
    }
    catch (const std::exception&)
    {
        FailParse(filePath, lineNumber, "invalid value for " + key + ": '" + token + "'");
    }

    return 0;
}

uint32_t
ParseUint(const std::string& token,
          const std::string& filePath,
          uint32_t lineNumber,
          const std::string& key)
{
    try
    {
        size_t consumed = 0;
        const unsigned long value = std::stoul(token, &consumed);
        if (consumed != token.size())
        {
            FailParse(filePath, lineNumber, "invalid value for " + key + ": '" + token + "'");
        }
        if (value > std::numeric_limits<uint32_t>::max())
        {
            FailParse(filePath, lineNumber, key + " exceeds uint32 range");
        }
        return static_cast<uint32_t>(value);
    }
    catch (const std::exception&)
    {
        FailParse(filePath, lineNumber, "invalid value for " + key + ": '" + token + "'");
    }

    return 0;
}

void
ValidateMatrixEpoch(const TrafficMatrixScenario& scenario,
                    const TrafficMatrixEpoch& epoch,
                    const std::string& filePath)
{
    constexpr double kCapacityToleranceGbps = 1e-8;
    constexpr double kDiagonalToleranceGbps = 1e-9;

    if (epoch.rateGbps.size() != scenario.numPorts)
    {
        NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " has wrong row count "
                                << epoch.rateGbps.size() << ", expected " << scenario.numPorts);
    }

    std::vector<double> columnSums(scenario.numPorts, 0.0);
    for (uint32_t row = 0; row < scenario.numPorts; ++row)
    {
        if (epoch.rateGbps[row].size() != scenario.numPorts)
        {
            NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " row " << row
                                    << " has wrong column count " << epoch.rateGbps[row].size()
                                    << ", expected " << scenario.numPorts);
        }

        double rowSum = 0.0;
        for (uint32_t col = 0; col < scenario.numPorts; ++col)
        {
            const double value = epoch.rateGbps[row][col];
            if (value < 0.0)
            {
                NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " row " << row
                                        << " col " << col << " is negative");
            }
            if (row == col && std::abs(value) > kDiagonalToleranceGbps)
            {
                NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex
                                        << " has non-zero diagonal entry at port " << row);
            }
            rowSum += value;
            columnSums[col] += value;
        }

        if (rowSum > scenario.portRateGbps + kCapacityToleranceGbps)
        {
            NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " row " << row << " sum "
                                    << rowSum << " exceeds port rate " << scenario.portRateGbps);
        }
    }

    if (scenario.mode == "feasible")
    {
        for (uint32_t col = 0; col < scenario.numPorts; ++col)
        {
            if (columnSums[col] > scenario.portRateGbps + kCapacityToleranceGbps)
            {
                NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " column " << col
                                        << " sum " << columnSums[col] << " exceeds port rate "
                                        << scenario.portRateGbps);
            }
        }
    }
    else if (scenario.mode != "oversubscribed_dst" && scenario.mode != "balanced_incast" &&
             scenario.mode != "demand_weighted" && scenario.mode != "demand_fitted" &&
             scenario.mode != "zipf_incast" && scenario.mode != "group_weighted")
    {
        NS_FATAL_ERROR(filePath << ": unsupported mode '" << scenario.mode << "'");
    }
}

} // namespace

TrafficMatrixScenario
LoadTrafficMatrixScenario(const std::string& matrixFile)
{
    std::ifstream input(matrixFile);
    if (!input.is_open())
    {
        NS_FATAL_ERROR("Failed to open matrix file " << matrixFile);
    }

    TrafficMatrixScenario scenario{};
    bool sawNumPorts = false;
    bool sawPortRate = false;
    bool sawNumEpochs = false;
    bool sawEpochDuration = false;
    bool sawMode = false;

    std::string line;
    uint32_t lineNumber = 0;
    while (std::getline(input, line))
    {
        ++lineNumber;
        if (IsBlankLine(line))
        {
            continue;
        }

        const auto tokens = SplitWhitespace(line);
        if (tokens[0] == "epoch")
        {
            if (!sawNumPorts || !sawPortRate || !sawNumEpochs || !sawEpochDuration || !sawMode)
            {
                FailParse(matrixFile, lineNumber, "epoch block encountered before complete header");
            }
            if (tokens.size() != 2)
            {
                FailParse(matrixFile, lineNumber, "epoch line must be 'epoch <index>'");
            }

            TrafficMatrixEpoch epoch{};
            epoch.epochIndex = ParseUint(tokens[1], matrixFile, lineNumber, "epoch index");
            epoch.startTime =
                MicroSeconds(epoch.epochIndex * scenario.epochDuration.GetMicroSeconds());
            epoch.stopTime = epoch.startTime + scenario.epochDuration;
            epoch.rateGbps.reserve(scenario.numPorts);

            for (uint32_t row = 0; row < scenario.numPorts; ++row)
            {
                if (!std::getline(input, line))
                {
                    FailParse(matrixFile, lineNumber, "unexpected EOF inside epoch matrix");
                }
                ++lineNumber;

                while (IsBlankLine(line))
                {
                    if (!std::getline(input, line))
                    {
                        FailParse(matrixFile, lineNumber, "unexpected EOF inside epoch matrix");
                    }
                    ++lineNumber;
                }

                const auto rowTokens = SplitWhitespace(line);
                if (rowTokens.size() != scenario.numPorts)
                {
                    FailParse(matrixFile,
                              lineNumber,
                              "matrix row has " + std::to_string(rowTokens.size()) +
                                  " columns, expected " + std::to_string(scenario.numPorts));
                }

                std::vector<double> rowRates;
                rowRates.reserve(scenario.numPorts);
                for (const auto& token : rowTokens)
                {
                    rowRates.push_back(ParseNonNegativeDouble(token, matrixFile, lineNumber));
                }
                epoch.rateGbps.push_back(rowRates);
            }

            ValidateMatrixEpoch(scenario, epoch, matrixFile);
            scenario.epochs.push_back(epoch);
            continue;
        }

        if (tokens.size() != 2)
        {
            FailParse(matrixFile, lineNumber, "expected '<key> <value>' header line");
        }

        const std::string& key = tokens[0];
        const std::string& value = tokens[1];
        if (key == "num_ports")
        {
            if (sawNumPorts)
            {
                FailParse(matrixFile, lineNumber, "duplicate num_ports");
            }
            scenario.numPorts = ParsePositiveUint(value, matrixFile, lineNumber, key);
            sawNumPorts = true;
        }
        else if (key == "port_rate_gbps")
        {
            if (sawPortRate)
            {
                FailParse(matrixFile, lineNumber, "duplicate port_rate_gbps");
            }
            scenario.portRateGbps = ParseNonNegativeDouble(value, matrixFile, lineNumber);
            if (scenario.portRateGbps <= 0.0)
            {
                FailParse(matrixFile, lineNumber, "port_rate_gbps must be positive");
            }
            sawPortRate = true;
        }
        else if (key == "num_epochs")
        {
            if (sawNumEpochs)
            {
                FailParse(matrixFile, lineNumber, "duplicate num_epochs");
            }
            scenario.numEpochs = ParsePositiveUint(value, matrixFile, lineNumber, key);
            sawNumEpochs = true;
        }
        else if (key == "epoch_duration_us")
        {
            if (sawEpochDuration)
            {
                FailParse(matrixFile, lineNumber, "duplicate epoch_duration_us");
            }
            scenario.epochDuration =
                MicroSeconds(ParsePositiveUint(value, matrixFile, lineNumber, key));
            sawEpochDuration = true;
        }
        else if (key == "mode")
        {
            if (sawMode)
            {
                FailParse(matrixFile, lineNumber, "duplicate mode");
            }
            scenario.mode = value;
            sawMode = true;
        }
        else
        {
            FailParse(matrixFile, lineNumber, "unknown header key '" + key + "'");
        }
    }

    if (!sawNumPorts || !sawPortRate || !sawNumEpochs || !sawEpochDuration || !sawMode)
    {
        NS_FATAL_ERROR(matrixFile << ": missing one or more required header keys");
    }
    if (scenario.epochs.size() != scenario.numEpochs)
    {
        NS_FATAL_ERROR(matrixFile << ": expected " << scenario.numEpochs << " epochs, parsed "
                                  << scenario.epochs.size());
    }
    return scenario;
}

void
ValidateTrafficMatrixScenario(const TrafficMatrixScenario& scenario, const std::string& sourcePath)
{
    for (const auto& epoch : scenario.epochs)
    {
        ValidateMatrixEpoch(scenario, epoch, sourcePath);
    }
}

TrafficMatrixPortSelection
ReduceTrafficMatrixPorts(const TrafficMatrixScenario& scenario, uint32_t portCount)
{
    NS_ABORT_MSG_IF(portCount < 2, "PortCount must be at least 2");

    TrafficMatrixPortSelection selection{};
    selection.scenario = scenario;
    selection.originalPortToReducedPort.resize(scenario.numPorts);
    if (portCount >= scenario.numPorts)
    {
        std::iota(selection.originalPortToReducedPort.begin(),
                  selection.originalPortToReducedPort.end(),
                  0);
        if (portCount == scenario.numPorts)
        {
            return selection;
        }

        selection.scenario.numPorts = portCount;
        for (auto& epoch : selection.scenario.epochs)
        {
            std::vector<std::vector<double>> expandedRates(portCount,
                                                           std::vector<double>(portCount, 0.0));
            for (uint32_t src = 0; src < scenario.numPorts; ++src)
            {
                for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
                {
                    expandedRates[src][dst] = epoch.rateGbps[src][dst];
                }
            }
            epoch.rateGbps = std::move(expandedRates);
        }
        ValidateTrafficMatrixScenario(selection.scenario, "expanded logical-port matrix");
        return selection;
    }

    std::vector<long double> portDemand(scenario.numPorts, 0.0L);
    std::vector<std::vector<long double>> pairDemand(
        scenario.numPorts,
        std::vector<long double>(scenario.numPorts, 0.0L));
    for (const auto& epoch : scenario.epochs)
    {
        for (uint32_t src = 0; src < scenario.numPorts; ++src)
        {
            for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
            {
                const long double demand = epoch.rateGbps[src][dst];
                if (src == dst || demand == 0.0L)
                {
                    continue;
                }
                portDemand[src] += demand;
                portDemand[dst] += demand;
                pairDemand[src][dst] += demand;
                pairDemand[dst][src] += demand;
            }
        }
    }

    std::vector<uint32_t> ports(scenario.numPorts);
    std::iota(ports.begin(), ports.end(), 0);
    std::sort(ports.begin(), ports.end(), [&portDemand](uint32_t left, uint32_t right) {
        if (portDemand[left] != portDemand[right])
        {
            return portDemand[left] > portDemand[right];
        }
        return left < right;
    });

    std::vector<long double> bucketDemand(portCount, 0.0L);
    std::vector<std::vector<uint32_t>> bucketMembers(portCount);
    for (uint32_t bucket = 0; bucket < portCount; ++bucket)
    {
        const uint32_t port = ports[bucket];
        selection.originalPortToReducedPort[port] = bucket;
        bucketMembers[bucket].push_back(port);
        bucketDemand[bucket] = portDemand[port];
    }

    const long double totalDemand = std::accumulate(portDemand.begin(), portDemand.end(), 0.0L);
    const long double targetBucketDemand = totalDemand / portCount;
    const long double balanceLimit =
        std::max(*std::max_element(portDemand.begin(), portDemand.end()),
                 1.25L * targetBucketDemand);

    for (uint32_t portIndex = portCount; portIndex < ports.size(); ++portIndex)
    {
        const uint32_t port = ports[portIndex];
        std::vector<uint32_t> candidates;
        for (uint32_t bucket = 0; bucket < portCount; ++bucket)
        {
            if (bucketDemand[bucket] + portDemand[port] <= balanceLimit + 1e-12L)
            {
                candidates.push_back(bucket);
            }
        }
        if (candidates.empty())
        {
            candidates.resize(portCount);
            std::iota(candidates.begin(), candidates.end(), 0);
        }

        uint32_t selectedBucket = candidates.front();
        long double selectedInternalDemand = std::numeric_limits<long double>::max();
        long double selectedProjectedDemand = std::numeric_limits<long double>::max();
        for (uint32_t bucket : candidates)
        {
            long double internalDemand = 0.0L;
            for (uint32_t member : bucketMembers[bucket])
            {
                internalDemand += pairDemand[port][member];
            }
            const long double projectedDemand = bucketDemand[bucket] + portDemand[port];
            if (internalDemand < selectedInternalDemand ||
                (internalDemand == selectedInternalDemand &&
                 (projectedDemand < selectedProjectedDemand ||
                  (projectedDemand == selectedProjectedDemand && bucket < selectedBucket))))
            {
                selectedBucket = bucket;
                selectedInternalDemand = internalDemand;
                selectedProjectedDemand = projectedDemand;
            }
        }
        selection.originalPortToReducedPort[port] = selectedBucket;
        bucketMembers[selectedBucket].push_back(port);
        bucketDemand[selectedBucket] += portDemand[port];
    }

    selection.scenario.numPorts = portCount;
    for (auto& epoch : selection.scenario.epochs)
    {
        std::vector<std::vector<double>> reducedRates(portCount,
                                                      std::vector<double>(portCount, 0.0));
        for (uint32_t src = 0; src < scenario.numPorts; ++src)
        {
            for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
            {
                const double demand = epoch.rateGbps[src][dst];
                if (demand == 0.0)
                {
                    continue;
                }
                const uint32_t reducedSrc = selection.originalPortToReducedPort[src];
                const uint32_t reducedDst = selection.originalPortToReducedPort[dst];
                if (reducedSrc == reducedDst)
                {
                    // Both original endpoints now belong to the same logical host. This demand
                    // is internal to that host and must not be rerouted onto another network port.
                    continue;
                }
                reducedRates[reducedSrc][reducedDst] += demand;
            }
        }

        for (auto& row : reducedRates)
        {
            const double rowSum = std::accumulate(row.begin(), row.end(), 0.0);
            if (rowSum > selection.scenario.portRateGbps)
            {
                const double factor = selection.scenario.portRateGbps / rowSum;
                for (double& value : row)
                {
                    value *= factor;
                }
            }
        }
        epoch.rateGbps = std::move(reducedRates);
    }

    ValidateTrafficMatrixScenario(selection.scenario, "communication-aware reduced matrix");
    return selection;
}
} // namespace hb

} // namespace ns3
