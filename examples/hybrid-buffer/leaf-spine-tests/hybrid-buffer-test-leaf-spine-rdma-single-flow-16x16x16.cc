#include "../helper/leaf-spine-sim-helper.h"

#include "ns3/command-line.h"
#include "ns3/core-module.h"
#include "ns3/system-path.h"

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <strings.h>

using namespace ns3;
using namespace ns3::hb;

namespace
{

constexpr uint32_t kNumSpines = 16;
constexpr uint32_t kNumLeafs = 16;
constexpr uint32_t kNumServersPerLeaf = 16;
constexpr uint32_t kNumHosts = kNumLeafs * kNumServersPerLeaf;
constexpr uint64_t kDefaultFlowSizeBytes = 150ull * 1024ull * 1024ull;

uint64_t
ResolveRdmaWindowBytes(uint64_t requestedWindowBytes, LeafSpineSimHelper& simHelper)
{
    const uint64_t resolved = requestedWindowBytes == 0 ? simHelper.GetBdp() : requestedWindowBytes;
    NS_ABORT_MSG_IF(resolved > std::numeric_limits<uint32_t>::max(),
                    "RDMA window exceeds uint32_t range: " << resolved);
    return resolved;
}

void
ConfigureBufferModel(LeafSpineSimHelper& simHelper, const std::string& bm)
{
    TrafficManagerConfig leafConfig = simHelper.GetLeafConfig();
    TrafficManagerConfig spineConfig = simHelper.GetSpineConfig();

    if (strcasecmp(bm.c_str(), "dt-evict") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "bbm") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::BANDWIDTH_AWARE;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "occamy") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::OCCAMY;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "pushout") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_EVICT_DRAM;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::PUSHOUT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else if (strcasecmp(bm.c_str(), "dt-spill") == 0)
    {
        leafConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        spineConfig.bufferModel = TrafficManagerConfig::BufferModel::DRAM_DIRECT;
        leafConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        spineConfig.bmPolicy = TrafficManagerConfig::BufferManagerPolicy::DT;
        leafConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        spineConfig.admissionPolicy = TrafficManagerConfig::AdmissionPolicy::HYBRID;
        leafConfig.sramBufferNum = 64 << 10;
        spineConfig.sramBufferNum = 64 << 10;
    }
    else
    {
        NS_ABORT_MSG("Unsupported buffer model: " << bm);
    }

    simHelper.SetLeafConfig(leafConfig);
    simHelper.SetSpineConfig(spineConfig);
}

std::string
BuildFlowCsvPath(const std::string& outputDir, const std::string& simName)
{
    const std::string filename = "rdma-flows-" + simName + ".csv";
    if (outputDir.empty())
    {
        return filename;
    }

    SystemPath::MakeDirectories(outputDir);
    return SystemPath::Append(outputDir, filename);
}

void
WriteSingleFlowCsv(const std::string& path,
                   uint32_t srcHost,
                   uint32_t dstHost,
                   uint64_t flowSizeBytes,
                   uint64_t flowStartTimeNs)
{
    std::ofstream output(path, std::ios::trunc);
    NS_ABORT_MSG_IF(!output.is_open(), "Failed to open RDMA flow CSV for writing: " << path);

    output << "src_server_id,dst_server_id,size_bytes,start_time_ns\n";
    output << srcHost << "," << dstHost << "," << flowSizeBytes << "," << flowStartTimeNs << "\n";
    output.close();
    NS_ABORT_MSG_IF(!output, "Failed to write RDMA flow CSV: " << path);
}

void
RunSelfTest()
{
    LeafSpineSimHelper simHelper("leaf-spine-rdma-single-flow-16x16x16-selftest",
                                 MilliSeconds(0),
                                 MilliSeconds(1));
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             DataRate("100Gbps"),
                             DataRate("100Gbps"),
                             MicroSeconds(1),
                             MicroSeconds(1));

    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(0, simHelper) != simHelper.GetBdp(),
                    "Expected default RDMA window to equal 1 BDP");
    NS_ABORT_MSG_IF(ResolveRdmaWindowBytes(4096, simHelper) != 4096,
                    "Expected explicit RDMA window override to be used");

    const std::string selfTestPath = BuildFlowCsvPath("", "leaf-spine-rdma-single-flow-selftest");
    WriteSingleFlowCsv(selfTestPath, 0, kNumHosts - 1, 4096, 1000);
    std::ifstream input(selfTestPath);
    NS_ABORT_MSG_IF(!input.is_open(), "Expected self-test RDMA flow CSV to exist");
    std::string header;
    std::string row;
    std::getline(input, header);
    std::getline(input, row);
    NS_ABORT_MSG_IF(header != "src_server_id,dst_server_id,size_bytes,start_time_ns",
                    "Unexpected RDMA flow CSV header");
    NS_ABORT_MSG_IF(row != "0,255,4096,1000", "Unexpected RDMA flow CSV row content");
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::PS);

    bool selfTest = true;
    std::string simName = "leaf-spine-rdma-single-flow-16x16x16";
    std::string bm = "dt-evict";
    std::string outputDir = "";
    std::string rdmaInitialRate = "";
    uint32_t srcHost = 0;
    uint32_t dstHost = kNumHosts - 1;
    uint64_t flowSizeBytes = kDefaultFlowSizeBytes;
    uint64_t flowStartTimeNs = 1000;
    uint32_t stopTimeMs = 1000;
    uint32_t measureWindowUs = 10;
    uint32_t progressIntervalUs = 0;
    uint64_t rdmaWindowBytes = 0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("SelfTest", "Run local script self-tests only.", selfTest);
    cmd.AddValue("SimName", "Simulation name used for the trace files.", simName);
    cmd.AddValue("bm", "Buffer model: dt-evict, bbm, occamy, dt-spill.", bm);
    cmd.AddValue("OutputDir", "Directory for generated trace outputs.", outputDir);
    cmd.AddValue("SrcHost", "Source host id in [0,255].", srcHost);
    cmd.AddValue("DstHost", "Destination host id in [0,255].", dstHost);
    cmd.AddValue("FlowSizeBytes", "Single RDMA flow size in bytes.", flowSizeBytes);
    cmd.AddValue("FlowStartTimeNs", "Single RDMA flow start time in nanoseconds.", flowStartTimeNs);
    cmd.AddValue("StopTimeMs", "Simulation stop time in milliseconds.", stopTimeMs);
    cmd.AddValue("MeasureWindowUs", "Tracing measure window in microseconds.", measureWindowUs);
    cmd.AddValue("ProgressIntervalUs",
                 "Print simulation progress every N microseconds. Set to 0 to disable.",
                 progressIntervalUs);
    cmd.AddValue("RdmaWindowBytes",
                 "RDMA window in bytes. Set to 0 to use exactly 1 BDP.",
                 rdmaWindowBytes);
    cmd.AddValue("RdmaInitialRate",
                 "Optional initial RDMA per-QP rate, for example 50Gbps. Empty keeps line rate.",
                 rdmaInitialRate);
    cmd.Parse(argc, argv);

    if (selfTest)
    {
        RunSelfTest();
        return 0;
    }

    NS_ABORT_MSG_IF(srcHost >= kNumHosts || dstHost >= kNumHosts, "Host id out of range");
    NS_ABORT_MSG_IF(srcHost == dstHost, "Source and destination hosts must differ");
    NS_ABORT_MSG_IF(flowSizeBytes == 0, "FlowSizeBytes must be > 0");

    const Time startTime = MilliSeconds(0);
    const Time stopTime = MilliSeconds(stopTimeMs);
    const Time linkDelay = MicroSeconds(1);
    const DataRate coreLinkCapacity("100Gbps");
    const DataRate edgeLinkCapacity("100Gbps");

    LeafSpineSimHelper simHelper(simName, startTime, stopTime);
    simHelper.ConfigTopology(kNumSpines,
                             kNumLeafs,
                             kNumServersPerLeaf,
                             coreLinkCapacity,
                             edgeLinkCapacity,
                             linkDelay,
                             linkDelay);
    if (!outputDir.empty())
    {
        simHelper.SetOutputDir(outputDir);
    }
    simHelper.SetEnableFlowMonitor(false);
    if (progressIntervalUs > 0)
    {
        simHelper.SetProgressInterval(MicroSeconds(progressIntervalUs));
    }
    simHelper.SetMTU(1500);
    ConfigureBufferModel(simHelper, bm);
    simHelper.SetRdmaWindow(static_cast<uint32_t>(ResolveRdmaWindowBytes(rdmaWindowBytes, simHelper)));
    if (!rdmaInitialRate.empty())
    {
        simHelper.SetRdmaInitialRate(DataRate(rdmaInitialRate));
    }

    const std::string rdmaFlowFile = BuildFlowCsvPath(outputDir, simName);
    WriteSingleFlowCsv(rdmaFlowFile, srcHost, dstHost, flowSizeBytes, flowStartTimeNs);
    simHelper.ConfigRdmaTraffic(rdmaFlowFile);

    simHelper.EnableGlobalStatsTracing();
    simHelper.EnableSramThroughputTracing(MicroSeconds(measureWindowUs));
    simHelper.EnableWBufferThroughputTracing(MicroSeconds(measureWindowUs));
    simHelper.EnableHbmThroughputTracing(MicroSeconds(measureWindowUs));

    simHelper.Run();

    const std::string expectedFctPath =
        !outputDir.empty() ? SystemPath::Append(SystemPath::Append(outputDir, "rdma"),
                                                "rdma-fct-" + simName + ".csv")
                           : ("rdma-fct-" + simName + ".csv");
    std::ifstream fctInput(expectedFctPath);
    NS_ABORT_MSG_IF(!fctInput.is_open(), "Expected RDMA FCT trace file to exist: " << expectedFctPath);

    return 0;
}
