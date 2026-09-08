/*
 * Copyright (c) 2026
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */

#include "ns3/data-rate.h"
#include "ns3/output-queue-manager.h"
#include "ns3/queue-size.h"
#include "ns3/simple-net-device-helper.h"
#include "ns3/simulator.h"
#include "ns3/test.h"
#include "ns3/traffic-control-helper.h"
#include "ns3/traffic-control-layer.h"
#include "ns3/traffic-manager-helper.h"
#include "ns3/traffic-manager.h"

using namespace ns3;

namespace
{

class TrafficManagerHelperEgressBufferTestCase : public TestCase
{
  public:
    TrafficManagerHelperEgressBufferTestCase()
        : TestCase("TrafficManagerHelper applies default and per-port egress buffer sizes")
    {
    }

  private:
    Ptr<TrafficManager> InstallTrafficManager(const TrafficManagerConfig& config)
    {
        Ptr<Node> node = CreateObject<Node>();
        node->AggregateObject(CreateObject<TrafficControlLayer>());

        SimpleNetDeviceHelper deviceHelper;
        deviceHelper.SetDeviceAttribute("DataRate", DataRateValue(DataRate("100Gbps")));

        NetDeviceContainer devices;
        for (uint32_t port = 0; port < config.nPort; ++port)
        {
            devices.Add(deviceHelper.Install(node));
        }

        TrafficControlHelper trafficControlHelper;
        trafficControlHelper.SetRootQueueDisc("ns3::PrioQueueDisc");
        trafficControlHelper.Install(devices);

        TrafficManagerHelper trafficManagerHelper(config);
        return trafficManagerHelper.Install(node);
    }

    void DoRun() override
    {
        TrafficManagerConfig defaultConfig;
        defaultConfig.nPort = 2;
        defaultConfig.nTrafficClass = 1;
        defaultConfig.bufferModel = TrafficManagerConfig::BufferModel::SRAM_ONLY;
        defaultConfig.egressBufferSize = 64 << 10;
        const uint64_t creditSize = defaultConfig.dramBufferSize;

        Ptr<TrafficManager> defaultManager = InstallTrafficManager(defaultConfig);
        const QueueSize defaultQueueSize(QueueSizeUnit::BYTES, (64U << 10) + creditSize);
        NS_TEST_EXPECT_MSG_EQ(defaultManager->GetOQManager(0)->GetEgressBufferSize(),
                              (64U << 10) + creditSize,
                              "port 0 should add one credit to the default egress buffer size");
        NS_TEST_EXPECT_MSG_EQ(defaultManager->GetOQManager(1)->GetEgressBufferSize(),
                              (64U << 10) + creditSize,
                              "port 1 should add one credit to the default egress buffer size");
        CheckQueueDiscSizes(defaultManager, defaultQueueSize);

        TrafficManagerConfig perPortConfig = defaultConfig;
        perPortConfig.egressBufferSizePerPort = {32U << 10, 128U << 10};

        Ptr<TrafficManager> perPortManager = InstallTrafficManager(perPortConfig);
        NS_TEST_EXPECT_MSG_EQ(perPortManager->GetOQManager(0)->GetEgressBufferSize(),
                              (32U << 10) + creditSize,
                              "port 0 should add one credit to its per-port egress buffer size");
        NS_TEST_EXPECT_MSG_EQ(perPortManager->GetOQManager(1)->GetEgressBufferSize(),
                              (128U << 10) + creditSize,
                              "port 1 should add one credit to its per-port egress buffer size");
        CheckQueueDiscSize(perPortManager->GetOQManager(0),
                           QueueSize(QueueSizeUnit::BYTES, (32U << 10) + creditSize));
        CheckQueueDiscSize(perPortManager->GetOQManager(1),
                           QueueSize(QueueSizeUnit::BYTES, (128U << 10) + creditSize));

        Simulator::Destroy();
    }

    void CheckQueueDiscSizes(Ptr<TrafficManager> manager, const QueueSize& expected)
    {
        for (uint32_t port = 0; port < manager->GetNPort(); ++port)
        {
            CheckQueueDiscSize(manager->GetOQManager(port), expected);
        }
    }

    void CheckQueueDiscSize(Ptr<OutputQueueManager> outputManager, const QueueSize& expected)
    {
        Ptr<QueueDisc> root = outputManager->GetRootQueueDisc();
        NS_TEST_EXPECT_MSG_EQ(root->GetMaxSize(),
                              expected,
                              "root queue size should include one credit");
        for (std::size_t index = 0; index < root->GetNQueueDiscClasses(); ++index)
        {
            NS_TEST_EXPECT_MSG_EQ(root->GetQueueDiscClass(index)->GetQueueDisc()->GetMaxSize(),
                                  expected,
                                  "child queue size should include one credit");
        }
    }
};

class TrafficManagerHelperTestSuite : public TestSuite
{
  public:
    TrafficManagerHelperTestSuite()
        : TestSuite("traffic-manager-helper", Type::UNIT)
    {
        AddTestCase(new TrafficManagerHelperEgressBufferTestCase(), TestCase::QUICK);
    }
};

static TrafficManagerHelperTestSuite g_trafficManagerHelperTestSuite;

} // namespace
