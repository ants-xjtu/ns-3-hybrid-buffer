#include "topology-config.h"

#include "ns3/core-module.h"

#include <yaml-cpp/yaml.h>

#include <filesystem>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>

namespace ns3
{
namespace hb
{

namespace
{

namespace fs = std::filesystem;

using Type = TopologyYamlConfig::Type;

constexpr uint64_t DEFAULT_HOST_QUEUE_DISC_BYTES = 64ULL * 1024 * 1024;

std::string
NodePath(const std::string& parent, const std::string& key)
{
    return parent.empty() ? key : parent + "." + key;
}

std::string
KeyName(const YAML::Node& key)
{
    return key.as<std::string>();
}

[[noreturn]] void
AbortYaml(const std::string& sourcePath, const std::string& message)
{
    NS_FATAL_ERROR(sourcePath << ": " << message);
    std::abort();
}

void
RejectUnknownKeys(const YAML::Node& node,
                  const std::set<std::string>& allowedKeys,
                  const std::string& path,
                  const std::string& sourcePath)
{
    NS_ABORT_MSG_IF(!node || !node.IsMap(), sourcePath << ": " << path << " must be a map");
    for (const auto& item : node)
    {
        const std::string key = KeyName(item.first);
        if (allowedKeys.find(key) == allowedKeys.end())
        {
            AbortYaml(sourcePath, "unknown key '" + NodePath(path, key) + "'");
        }
    }
}

template <typename T>
T
Require(const YAML::Node& node,
        const std::string& key,
        const std::string& path,
        const std::string& sourcePath)
{
    const YAML::Node child = node[key];
    if (!child)
    {
        AbortYaml(sourcePath, "missing required key '" + NodePath(path, key) + "'");
    }
    try
    {
        return child.as<T>();
    }
    catch (const YAML::Exception& ex)
    {
        AbortYaml(sourcePath,
                  "invalid value for '" + NodePath(path, key) + "': " + ex.what());
    }
}

template <typename T>
T
Optional(const YAML::Node& node,
         const std::string& key,
         const std::string& path,
         const std::string& sourcePath,
         const T& defaultValue)
{
    const YAML::Node child = node[key];
    if (!child)
    {
        return defaultValue;
    }
    try
    {
        return child.as<T>();
    }
    catch (const YAML::Exception& ex)
    {
        AbortYaml(sourcePath,
                  "invalid value for '" + NodePath(path, key) + "': " + ex.what());
    }
}

Type
ParseType(const std::string& value, const std::string& sourcePath)
{
    if (value == "star")
    {
        return Type::STAR;
    }
    if (value == "leafSpine")
    {
        return Type::LEAF_SPINE;
    }
    AbortYaml(sourcePath, "Topology.type must be 'star' or 'leafSpine'");
}

std::string
ResolvePathRelativeToYaml(const std::string& yamlPath, const std::string& childPath)
{
    fs::path path(childPath);
    if (!path.is_absolute())
    {
        path = fs::path(yamlPath).parent_path() / path;
    }
    path = path.lexically_normal();
    if (!fs::exists(path))
    {
        NS_FATAL_ERROR(yamlPath << ": dramConfigPath does not exist: " << path.string());
    }
    return path.string();
}

void
RejectSweepFields(const YAML::Node& root, const std::string& sourcePath)
{
    const std::set<std::string> forbidden = {
        "bm",
        "bufferModel",
        "bmPolicy",
        "admissionPolicy",
        "workload",
        "matrixFile",
        "csvDir",
        "rdmaFlowFile",
        "cdfFile",
        "numRounds",
        "messageSizeBytes",
        "maxNodeRxBytes",
        "matrixRateScale",
        "simName",
        "outputDir",
    };

    for (const auto& item : root)
    {
        const std::string key = KeyName(item.first);
        if (forbidden.find(key) != forbidden.end())
        {
            AbortYaml(sourcePath, "sweep field '" + key + "' must be passed by command line");
        }
    }
}

TopologyYamlConfig::Topology
ParseTopology(const YAML::Node& node, const std::string& sourcePath)
{
    RejectUnknownKeys(node,
                      {"type", "numHosts", "numSpines", "numLeaves", "serversPerLeaf"},
                      "Topology",
                      sourcePath);

    TopologyYamlConfig::Topology topology;
    topology.type = ParseType(Require<std::string>(node, "type", "Topology", sourcePath),
                              sourcePath);
    if (topology.type == Type::STAR)
    {
        topology.numHosts = Require<uint32_t>(node, "numHosts", "Topology", sourcePath);
        NS_ABORT_MSG_IF(topology.numHosts == 0, sourcePath << ": Topology.numHosts must be > 0");
    }
    else
    {
        topology.numSpines = Require<uint32_t>(node, "numSpines", "Topology", sourcePath);
        topology.numLeaves = Require<uint32_t>(node, "numLeaves", "Topology", sourcePath);
        topology.serversPerLeaf =
            Require<uint32_t>(node, "serversPerLeaf", "Topology", sourcePath);
        NS_ABORT_MSG_IF(topology.numSpines == 0,
                        sourcePath << ": Topology.numSpines must be > 0");
        NS_ABORT_MSG_IF(topology.numLeaves == 0,
                        sourcePath << ": Topology.numLeaves must be > 0");
        NS_ABORT_MSG_IF(topology.serversPerLeaf == 0,
                        sourcePath << ": Topology.serversPerLeaf must be > 0");
    }
    return topology;
}

TopologyYamlConfig::Links
ParseLinks(const YAML::Node& node, Type type, const std::string& sourcePath)
{
    RejectUnknownKeys(node,
                      {"hostToSwitchRate",
                       "switchToHostRate",
                       "delayUs",
                       "coreRate",
                       "edgeRate",
                       "coreDelayUs",
                       "edgeDelayUs",
                       "mtu"},
                      "Links",
                      sourcePath);

    TopologyYamlConfig::Links links;
    links.mtu = Require<uint32_t>(node, "mtu", "Links", sourcePath);
    NS_ABORT_MSG_IF(links.mtu == 0, sourcePath << ": Links.mtu must be > 0");
    if (type == Type::STAR)
    {
        links.hostToSwitchRate = Require<std::string>(node, "hostToSwitchRate", "Links", sourcePath);
        links.switchToHostRate = Require<std::string>(node, "switchToHostRate", "Links", sourcePath);
        links.delayUs = Require<uint32_t>(node, "delayUs", "Links", sourcePath);
    }
    else
    {
        links.coreRate = Require<std::string>(node, "coreRate", "Links", sourcePath);
        links.edgeRate = Require<std::string>(node, "edgeRate", "Links", sourcePath);
        links.coreDelayUs = Require<uint32_t>(node, "coreDelayUs", "Links", sourcePath);
        links.edgeDelayUs = Require<uint32_t>(node, "edgeDelayUs", "Links", sourcePath);
    }
    return links;
}

std::set<std::string>
BaseTmKeys()
{
    return {"nTrafficClass",
            "sramBufferSize",
            "sramBufferNum",
            "dramBufferSize",
            "dramBufferNum",
            "dramAtomicOpsize",
            "dramChannelNum",
            "dramClockPeriodPs",
            "dramConfigPath",
            "wcacheChunkSize",
            "wcacheChunkNum"};
}

void
ParseBaseTmFields(const YAML::Node& node,
                  const std::string& path,
                  const std::string& sourcePath,
                  uint32_t& nTrafficClass,
                  uint32_t& sramBufferSize,
                  uint32_t& sramBufferNum,
                  uint32_t& dramBufferSize,
                  uint32_t& dramBufferNum,
                  uint32_t& dramAtomicOpsize,
                  uint32_t& dramChannelNum,
                  uint64_t& dramClockPeriodPs,
                  uint32_t& wcacheChunkSize,
                  uint32_t& wcacheChunkNum,
                  std::string& dramConfigPath)
{
    nTrafficClass = Require<uint32_t>(node, "nTrafficClass", path, sourcePath);
    sramBufferSize = Require<uint32_t>(node, "sramBufferSize", path, sourcePath);
    sramBufferNum = Require<uint32_t>(node, "sramBufferNum", path, sourcePath);
    dramBufferSize = Require<uint32_t>(node, "dramBufferSize", path, sourcePath);
    dramBufferNum = Require<uint32_t>(node, "dramBufferNum", path, sourcePath);
    dramAtomicOpsize = Require<uint32_t>(node, "dramAtomicOpsize", path, sourcePath);
    dramChannelNum = Require<uint32_t>(node, "dramChannelNum", path, sourcePath);
    dramClockPeriodPs = Require<uint64_t>(node, "dramClockPeriodPs", path, sourcePath);
    wcacheChunkSize = Require<uint32_t>(node, "wcacheChunkSize", path, sourcePath);
    wcacheChunkNum = Require<uint32_t>(node, "wcacheChunkNum", path, sourcePath);
    dramConfigPath = ResolvePathRelativeToYaml(
        sourcePath,
        Require<std::string>(node, "dramConfigPath", path, sourcePath));
}

TopologyYamlConfig::StarTrafficManager
ParseStarTrafficManager(const YAML::Node& node, const std::string& sourcePath)
{
    auto keys = BaseTmKeys();
    keys.insert("egressBufferSize");
    keys.insert("maxVOQSize");
    keys.insert("hostQueueDiscBytes");
    RejectUnknownKeys(node, keys, "TrafficManager", sourcePath);

    TopologyYamlConfig::StarTrafficManager tm;
    ParseBaseTmFields(node,
                      "TrafficManager",
                      sourcePath,
                      tm.nTrafficClass,
                      tm.sramBufferSize,
                      tm.sramBufferNum,
                      tm.dramBufferSize,
                      tm.dramBufferNum,
                      tm.dramAtomicOpsize,
                      tm.dramChannelNum,
                      tm.dramClockPeriodPs,
                      tm.wcacheChunkSize,
                      tm.wcacheChunkNum,
                      tm.dramConfigPath);
    tm.egressBufferSize = Require<uint64_t>(node, "egressBufferSize", "TrafficManager", sourcePath);
    tm.maxVOQSize = Optional<uint64_t>(node, "maxVOQSize", "TrafficManager", sourcePath, 0);
    tm.hostQueueDiscBytes = Optional<uint64_t>(node,
                                               "hostQueueDiscBytes",
                                               "TrafficManager",
                                               sourcePath,
                                               DEFAULT_HOST_QUEUE_DISC_BYTES);
    return tm;
}

TopologyYamlConfig::LeafTrafficManager
ParseLeafTrafficManager(const YAML::Node& node, const std::string& sourcePath)
{
    auto keys = BaseTmKeys();
    keys.insert("downlinkEgressBufferSize");
    keys.insert("uplinkEgressBufferSize");
    keys.insert("downlinkVoqMaxQueueSize");
    keys.insert("uplinkVoqMaxQueueSize");
    keys.insert("hostQueueDiscBytes");
    RejectUnknownKeys(node, keys, "TrafficManager.leaf", sourcePath);

    TopologyYamlConfig::LeafTrafficManager tm;
    ParseBaseTmFields(node,
                      "TrafficManager.leaf",
                      sourcePath,
                      tm.nTrafficClass,
                      tm.sramBufferSize,
                      tm.sramBufferNum,
                      tm.dramBufferSize,
                      tm.dramBufferNum,
                      tm.dramAtomicOpsize,
                      tm.dramChannelNum,
                      tm.dramClockPeriodPs,
                      tm.wcacheChunkSize,
                      tm.wcacheChunkNum,
                      tm.dramConfigPath);
    tm.downlinkEgressBufferSize =
        Require<uint64_t>(node, "downlinkEgressBufferSize", "TrafficManager.leaf", sourcePath);
    tm.uplinkEgressBufferSize =
        Require<uint64_t>(node, "uplinkEgressBufferSize", "TrafficManager.leaf", sourcePath);
    tm.downlinkVoqMaxQueueSize =
        Require<uint64_t>(node, "downlinkVoqMaxQueueSize", "TrafficManager.leaf", sourcePath);
    tm.uplinkVoqMaxQueueSize =
        Require<uint64_t>(node, "uplinkVoqMaxQueueSize", "TrafficManager.leaf", sourcePath);
    tm.hostQueueDiscBytes = Optional<uint64_t>(node,
                                               "hostQueueDiscBytes",
                                               "TrafficManager.leaf",
                                               sourcePath,
                                               DEFAULT_HOST_QUEUE_DISC_BYTES);
    return tm;
}

TopologyYamlConfig::SpineTrafficManager
ParseSpineTrafficManager(const YAML::Node& node, const std::string& sourcePath)
{
    auto keys = BaseTmKeys();
    keys.insert("egressBufferSize");
    keys.insert("voqMaxQueueSize");
    RejectUnknownKeys(node, keys, "TrafficManager.spine", sourcePath);

    TopologyYamlConfig::SpineTrafficManager tm;
    ParseBaseTmFields(node,
                      "TrafficManager.spine",
                      sourcePath,
                      tm.nTrafficClass,
                      tm.sramBufferSize,
                      tm.sramBufferNum,
                      tm.dramBufferSize,
                      tm.dramBufferNum,
                      tm.dramAtomicOpsize,
                      tm.dramChannelNum,
                      tm.dramClockPeriodPs,
                      tm.wcacheChunkSize,
                      tm.wcacheChunkNum,
                      tm.dramConfigPath);
    tm.egressBufferSize =
        Require<uint64_t>(node, "egressBufferSize", "TrafficManager.spine", sourcePath);
    tm.voqMaxQueueSize =
        Require<uint64_t>(node, "voqMaxQueueSize", "TrafficManager.spine", sourcePath);
    return tm;
}

} // namespace

TopologyYamlConfig
LoadTopologyYaml(const std::string& path)
{
    TopologyYamlConfig config;
    config.sourcePath = path;

    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& ex)
    {
        NS_FATAL_ERROR(path << ": failed to load YAML: " << ex.what());
    }

    RejectUnknownKeys(root, {"Topology", "Links", "TrafficManager"}, "", path);
    RejectSweepFields(root, path);
    const YAML::Node topologyNode = root["Topology"];
    const YAML::Node linksNode = root["Links"];
    const YAML::Node tmNode = root["TrafficManager"];
    if (!topologyNode)
    {
        AbortYaml(path, "missing required key 'Topology'");
    }
    if (!linksNode)
    {
        AbortYaml(path, "missing required key 'Links'");
    }
    if (!tmNode)
    {
        AbortYaml(path, "missing required key 'TrafficManager'");
    }

    config.topology = ParseTopology(topologyNode, path);
    config.links = ParseLinks(linksNode, config.topology.type, path);
    if (config.topology.type == Type::STAR)
    {
        config.starTrafficManager = ParseStarTrafficManager(tmNode, path);
    }
    else
    {
        RejectUnknownKeys(tmNode, {"leaf", "spine"}, "TrafficManager", path);
        if (!tmNode["leaf"] || !tmNode["spine"])
        {
            AbortYaml(path, "leafSpine requires both TrafficManager.leaf and TrafficManager.spine");
        }
        config.leafTrafficManager = ParseLeafTrafficManager(tmNode["leaf"], path);
        config.spineTrafficManager = ParseSpineTrafficManager(tmNode["spine"], path);
    }
    return config;
}

} // namespace hb
} // namespace ns3
