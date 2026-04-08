/*
 * Copyright (c) 2026
 */

#include "../helper/star-sim-helper.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <cmath>
#include <iomanip>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ns3;

namespace
{

struct TrafficMatrixEpoch
{
    uint32_t epochIndex;
    Time startTime;
    Time stopTime;
    std::vector<std::vector<double>> rateGbps;
};

struct TrafficMatrixScenario
{
    uint32_t numPorts;
    double portRateGbps;
    uint32_t numEpochs;
    Time epochDuration;
    std::string mode;
    std::vector<TrafficMatrixEpoch> epochs;
};

static std::vector<std::string>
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

static bool
IsBlankLine(const std::string& line)
{
    return SplitWhitespace(line).empty();
}

[[noreturn]] static void
FailParse(const std::string& filePath, uint32_t lineNumber, const std::string& message)
{
    NS_FATAL_ERROR(filePath << ":" << lineNumber << ": " << message);
}

static double
ParseNonNegativeDouble(const std::string& token,
                       const std::string& filePath,
                       uint32_t lineNumber)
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

static uint32_t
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

static uint32_t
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

static void
ValidateMatrixEpoch(const TrafficMatrixScenario& scenario,
                    const TrafficMatrixEpoch& epoch,
                    const std::string& filePath)
{
    constexpr double kTolerance = 1e-9;

    if (epoch.rateGbps.size() != scenario.numPorts)
    {
        NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex
                                << " has wrong row count " << epoch.rateGbps.size()
                                << ", expected " << scenario.numPorts);
    }

    std::vector<double> columnSums(scenario.numPorts, 0.0);
    for (uint32_t row = 0; row < scenario.numPorts; ++row)
    {
        if (epoch.rateGbps[row].size() != scenario.numPorts)
        {
            NS_FATAL_ERROR(filePath << ": epoch " << epoch.epochIndex
                                    << " row " << row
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

static TrafficMatrixScenario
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
            epoch.startTime = MilliSeconds(epoch.epochIndex * scenario.epochDuration.GetMilliSeconds());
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
        else if (key == "epoch_duration_ms")
        {
            if (sawEpochDuration)
            {
                FailParse(matrixFile, lineNumber, "duplicate epoch_duration_ms");
            }
            scenario.epochDuration = MilliSeconds(ParsePositiveUint(value, matrixFile, lineNumber, key));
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

static void
RunMatrixParserSelfTest(const std::string& validFile,
                        const std::string& invalidDiagonalFile,
                        const std::string& invalidFeasibleFile)
{
    NS_ABORT_MSG_IF(invalidDiagonalFile.empty(), "expected invalid diagonal test file");
    NS_ABORT_MSG_IF(invalidFeasibleFile.empty(), "expected invalid feasible test file");

    const auto scenario = LoadTrafficMatrixScenario(validFile);
    NS_ABORT_MSG_IF(scenario.numPorts != 4, "expected 4 ports in valid matrix self-test");
    NS_ABORT_MSG_IF(scenario.numEpochs != 2, "expected 2 epochs in valid matrix self-test");
    NS_ABORT_MSG_IF(scenario.epochs.size() != 2, "expected 2 parsed epochs in valid matrix self-test");
    NS_ABORT_MSG_IF(std::abs(scenario.epochs[0].rateGbps[0][1] - 10.0) > 1e-9,
                    "expected epoch0[0][1] to equal 10");
    NS_ABORT_MSG_IF(std::abs(scenario.epochs[1].rateGbps[3][0] - 15.0) > 1e-9,
                    "expected epoch1[3][0] to equal 15");
}

} // namespace

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferBackboneMatrixTest");

class BackboneMatrixSimHelper : public StarSimHelper
{
  public:
    BackboneMatrixSimHelper(std::string simName, Time start, Time stop)
        : StarSimHelper(simName, start, stop)
    {
    }

    ~BackboneMatrixSimHelper() override = default;
};

static void
InstallMatrixTraffic(BackboneMatrixSimHelper& simHelper,
                     const TrafficMatrixScenario& scenario,
                     uint32_t pktSize)
{
    for (const auto& epoch : scenario.epochs)
    {
        for (uint32_t src = 0; src < scenario.numPorts; ++src)
        {
            for (uint32_t dst = 0; dst < scenario.numPorts; ++dst)
            {
                const double rateGbps = epoch.rateGbps[src][dst];
                if (src == dst || rateGbps <= 0.0)
                {
                    continue;
                }

                std::ostringstream rateStream;
                rateStream << std::fixed << std::setprecision(6) << rateGbps << "Gbps";
                simHelper.AddFlow(src,
                                  dst,
                                  epoch.startTime,
                                  epoch.stopTime,
                                  DataRate(rateStream.str()),
                                  0,
                                  "ns3::ConstantRandomVariable[Constant=1000]",
                                  "ns3::ConstantRandomVariable[Constant=0]",
                                  pktSize);
            }
        }
    }
}

} // namespace hb

} // namespace ns3

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    std::string matrixFile;
    std::string invalidDiagonalFile;
    std::string invalidFeasibleFile;
    std::string expectFailureFile;
    double portRateGbps = 0.0;
    uint32_t linkDelayUs = 1;
    uint32_t pktSize = 1000;
    bool enableTracing = false;
    bool selfTest = false;
    bool smokeRun = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("MatrixFile", "Path to the valid traffic matrix file.", matrixFile);
    cmd.AddValue("InvalidDiagonalFile",
                 "Path to a traffic matrix file with a diagonal validation error.",
                 invalidDiagonalFile);
    cmd.AddValue("InvalidFeasibleFile",
                 "Path to a traffic matrix file with a feasible-mode validation error.",
                 invalidFeasibleFile);
    cmd.AddValue("SelfTest", "Run parser self-test mode.", selfTest);
    cmd.AddValue("ExpectFailureFile",
                 "Path to a matrix file that must fail parser validation.",
                 expectFailureFile);
    cmd.AddValue("PortRate", "Per-port line rate in Gbps. Defaults to the matrix file value.",
                 portRateGbps);
    cmd.AddValue("LinkDelayUs", "One-way link delay in microseconds.", linkDelayUs);
    cmd.AddValue("PktSize", "MTU / packet size in bytes used for UDP sends.", pktSize);
    cmd.AddValue("EnableTracing", "Enable high-volume switch tracing for smoke runs.", enableTracing);
    cmd.AddValue("SmokeRun", "Run a small end-to-end backbone smoke simulation.", smokeRun);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        NS_ABORT_MSG_IF(matrixFile.empty(), "SelfTest requires MatrixFile");
        RunMatrixParserSelfTest(matrixFile, invalidDiagonalFile, invalidFeasibleFile);
        return 0;
    }

    if (!expectFailureFile.empty())
    {
        (void)LoadTrafficMatrixScenario(expectFailureFile);
        NS_FATAL_ERROR("expected parser failure did not occur for " << expectFailureFile);
    }

    NS_ABORT_MSG_IF(matrixFile.empty(), "MatrixFile is required");
    const auto scenario = LoadTrafficMatrixScenario(matrixFile);

    if (smokeRun)
    {
        const double effectivePortRateGbps =
            portRateGbps > 0.0 ? portRateGbps : scenario.portRateGbps;
        NS_ABORT_MSG_IF(std::abs(effectivePortRateGbps - scenario.portRateGbps) > 1e-9,
                        "PortRate must match port_rate_gbps in the matrix file for SmokeRun");

        const Time simStart = Seconds(0);
        const Time simStop = scenario.epochs.back().stopTime + scenario.epochDuration;

        ns3::hb::BackboneMatrixSimHelper simHelper("backbone-matrix-udp-smoke", simStart, simStop);
        simHelper.ConfigTopology(scenario.numPorts,
                                 DataRate(std::to_string(effectivePortRateGbps) + "Gbps"),
                                 DataRate(std::to_string(effectivePortRateGbps) + "Gbps"),
                                 MicroSeconds(linkDelayUs));
        simHelper.SetMTU(pktSize);
        InstallMatrixTraffic(simHelper, scenario, pktSize);

        if (enableTracing)
        {
            simHelper.EnableAllTracing(MicroSeconds(10));
        }

        simHelper.Run();
        return 0;
    }

    return 0;
}
