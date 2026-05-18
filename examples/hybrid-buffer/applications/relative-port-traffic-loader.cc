#include "relative-port-traffic-loader.h"

#include "ns3/core-module.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace ns3
{

namespace hb
{

namespace
{

namespace fs = std::filesystem;

std::string
Trim(const std::string& value)
{
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
    {
        return "";
    }
    const auto end = value.find_last_not_of(" \t\r\n");
    return value.substr(start, end - start + 1);
}

std::vector<std::string>
SplitCsvLine(const std::string& line)
{
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ','))
    {
        fields.push_back(Trim(field));
    }

    if (!line.empty() && line.back() == ',')
    {
        fields.push_back("");
    }

    return fields;
}

bool
EndsWithCsv(const fs::path& path)
{
    const std::string extension = path.extension().string();
    std::string lowered(extension.size(), '\0');
    std::transform(extension.begin(),
                   extension.end(),
                   lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lowered == ".csv";
}

std::vector<fs::path>
ResolveSourceFiles(const std::string& csvDir, uint32_t numPorts)
{
    fs::path dir(csvDir);
    NS_ABORT_MSG_IF(!fs::exists(dir), "CsvDir does not exist: " << csvDir);
    NS_ABORT_MSG_IF(!fs::is_directory(dir), "CsvDir must be a directory: " << csvDir);

    std::vector<fs::path> csvFiles;
    for (const auto& entry : fs::directory_iterator(dir))
    {
        if (entry.is_regular_file() && EndsWithCsv(entry.path()))
        {
            csvFiles.push_back(entry.path());
        }
    }

    std::sort(csvFiles.begin(), csvFiles.end());
    NS_ABORT_MSG_IF(csvFiles.empty(), "CsvDir contains no CSV files: " << csvDir);

    std::vector<fs::path> mapped(numPorts);
    std::vector<bool> occupied(numPorts, false);
    bool usedExplicitNames = false;
    std::regex explicitRegex("^(port|src)([0-9]+)", std::regex::icase);
    std::smatch match;

    for (const auto& path : csvFiles)
    {
        const std::string stem = path.stem().string();
        if (!std::regex_search(stem, match, explicitRegex))
        {
            continue;
        }

        usedExplicitNames = true;
        const uint32_t src = static_cast<uint32_t>(std::stoul(match[2].str()));
        NS_ABORT_MSG_IF(src >= numPorts,
                        "CSV file source index out of range for " << path << ": " << src);
        NS_ABORT_MSG_IF(occupied[src], "Duplicate CSV file mapping for source port " << src);
        mapped[src] = path;
        occupied[src] = true;
    }

    if (usedExplicitNames)
    {
        for (uint32_t src = 0; src < numPorts; ++src)
        {
            NS_ABORT_MSG_IF(!occupied[src], "Missing CSV file for source port " << src);
        }
        return mapped;
    }

    NS_ABORT_MSG_IF(csvFiles.size() != numPorts,
                    "CsvDir must contain exactly " << numPorts
                                                  << " CSV files when filenames do not encode src ids");
    return csvFiles;
}

void
ValidateHeader(const std::vector<std::string>& headerFields, uint32_t numPorts, const fs::path& path)
{
    NS_ABORT_MSG_IF(headerFields.size() != numPorts,
                    "CSV header in " << path << " must contain " << numPorts
                                      << " columns (time_us + " << (numPorts - 1) << " destinations)");
    NS_ABORT_MSG_IF(headerFields[0] != "time_us",
                    "CSV header in " << path << " must start with time_us");

    for (uint32_t offset = 0; offset + 1 < numPorts; ++offset)
    {
        const std::string expected = "port" + std::to_string(offset) + "_bytes";
        NS_ABORT_MSG_IF(headerFields[offset + 1] != expected,
                        "CSV header in " << path << " expected column " << expected
                                          << " at position " << (offset + 1));
    }
}

void
LoadSourceCsv(const fs::path& path,
              uint32_t src,
              RelativePortTrafficScenario& scenario)
{
    std::ifstream input(path);
    NS_ABORT_MSG_IF(!input.is_open(), "Failed to open CSV file: " << path);

    std::string line;
    NS_ABORT_MSG_IF(!std::getline(input, line), "CSV file is empty: " << path);
    ValidateHeader(SplitCsvLine(line), scenario.numPorts, path);

    int64_t lastTimeUs = -1;
    uint32_t lineNumber = 1;
    while (std::getline(input, line))
    {
        ++lineNumber;
        if (Trim(line).empty())
        {
            continue;
        }

        const auto fields = SplitCsvLine(line);
        NS_ABORT_MSG_IF(fields.size() != scenario.numPorts,
                        "CSV row " << lineNumber << " in " << path << " must contain "
                                   << scenario.numPorts << " columns");

        const int64_t timeUs = std::stoll(fields[0]);
        NS_ABORT_MSG_IF(timeUs < 0, "CSV row " << lineNumber << " in " << path << " has negative time");
        NS_ABORT_MSG_IF(timeUs < lastTimeUs,
                        "CSV row " << lineNumber << " in " << path
                                   << " must be time-monotonic");
        lastTimeUs = timeUs;

        const Time eventTime = MicroSeconds(timeUs);
        if (eventTime > scenario.lastEventTime)
        {
            scenario.lastEventTime = eventTime;
        }

        for (uint32_t offset = 0; offset + 1 < scenario.numPorts; ++offset)
        {
            const uint64_t bytes = std::stoull(fields[offset + 1]);
            if (bytes == 0)
            {
                continue;
            }

            const uint32_t dst = (src + offset + 1) % scenario.numPorts;
            auto& flow = scenario.flows[src][dst];
            flow.events.push_back({eventTime, bytes});
            flow.totalBytes += bytes;
            scenario.totalBytesPerSource[src] += bytes;
        }
    }
}

} // namespace

RelativePortTrafficScenario
LoadRelativePortTrafficScenario(const std::string& csvDir, uint32_t numPorts)
{
    NS_ABORT_MSG_IF(numPorts < 2, "Relative-port traffic requires at least 2 ports");

    RelativePortTrafficScenario scenario;
    scenario.numPorts = numPorts;
    scenario.flows.assign(numPorts, std::vector<RelativePortTrafficFlow>(numPorts));
    scenario.totalBytesPerSource.assign(numPorts, 0);

    const auto sourceFiles = ResolveSourceFiles(csvDir, numPorts);
    for (uint32_t src = 0; src < numPorts; ++src)
    {
        LoadSourceCsv(sourceFiles[src], src, scenario);
    }

    bool hasTraffic = false;
    for (uint32_t src = 0; src < numPorts; ++src)
    {
        if (scenario.totalBytesPerSource[src] != 0)
        {
            hasTraffic = true;
            break;
        }
    }
    NS_ABORT_MSG_IF(!hasTraffic, "Relative-port CSV scenario contains no traffic");

    return scenario;
}

Time
EstimateRelativePortDrainTime(const RelativePortTrafficScenario& scenario, DataRate senderLinkRate)
{
    NS_ABORT_MSG_IF(senderLinkRate.GetBitRate() == 0, "senderLinkRate must be positive");

    uint64_t maxSourceBytes = 0;
    for (uint64_t sourceBytes : scenario.totalBytesPerSource)
    {
        maxSourceBytes = std::max(maxSourceBytes, sourceBytes);
    }

    const double seconds =
        static_cast<double>(maxSourceBytes * 8) / static_cast<double>(senderLinkRate.GetBitRate());
    return Seconds(seconds);
}

} // namespace hb

} // namespace ns3
