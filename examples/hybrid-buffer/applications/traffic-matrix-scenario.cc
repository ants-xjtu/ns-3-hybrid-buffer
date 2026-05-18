#include "traffic-matrix-scenario.h"

#include "ns3/core-module.h"

#include <cmath>
#include <fstream>
#include <limits>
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
    constexpr double kTolerance = 1e-9;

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
            if (row == col && std::abs(value) > kTolerance)
            {
                NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex
                                        << " has non-zero diagonal entry at port " << row);
            }
            rowSum += value;
            columnSums[col] += value;
        }

        if (rowSum > scenario.portRateGbps + kTolerance)
        {
            NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " row " << row
                                    << " sum " << rowSum
                                    << " exceeds port rate " << scenario.portRateGbps);
        }
    }

    if (scenario.mode == "feasible")
    {
        for (uint32_t col = 0; col < scenario.numPorts; ++col)
        {
            if (columnSums[col] > scenario.portRateGbps + kTolerance)
            {
                NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex << " column " << col
                                        << " sum " << columnSums[col]
                                        << " exceeds port rate " << scenario.portRateGbps);
            }
        }
    }
    else if (scenario.mode != "oversubscribed_dst")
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

} // namespace hb

} // namespace ns3
