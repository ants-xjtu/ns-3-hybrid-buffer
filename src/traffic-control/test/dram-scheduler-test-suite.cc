/*
 * Copyright (c) 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 */

#include "ns3/dram-scheduler.h"
#include "ns3/test.h"

#include <vector>

using namespace ns3;

namespace
{

class DramSchedulerStableWriteOrderTestCase : public TestCase
{
  public:
    DramSchedulerStableWriteOrderTestCase()
        : TestCase("DRAM scheduler orders writes by rank and then arrival order"),
          m_acceptRequests(false)
    {
    }

  private:
    Ptr<DramRequest> MakeWriteRequest(uint32_t bufferId, uint64_t rank)
    {
        Ptr<DramRequest> request = Create<DramRequest>();
        request->SetType(DramRequest::WRITE);
        request->SetBufferId(bufferId);
        request->SetBaseAddr(bufferId);
        request->SetChannelId(0);
        request->SetSize(1);
        request->SetRank(rank);
        return request;
    }

    bool Send(Ptr<DramRequest> request)
    {
        if (!m_acceptRequests)
        {
            return false;
        }
        m_dequeuedBufferIds.push_back(request->GetBufferId());
        return true;
    }

    void DoRun() override
    {
        Ptr<DramRequestScheduler> scheduler = CreateObject<DramRequestScheduler>();
        scheduler->SetSendRequestCallback(
            MakeCallback(&DramSchedulerStableWriteOrderTestCase::Send, this));

        scheduler->EnqueueReq(MakeWriteRequest(1, 3));
        scheduler->EnqueueReq(MakeWriteRequest(2, 0));
        scheduler->EnqueueReq(MakeWriteRequest(3, 0));
        scheduler->EnqueueReq(MakeWriteRequest(4, 1));

        m_acceptRequests = true;
        scheduler->Schedule();

        const std::vector<uint32_t> expected{2, 3, 4, 1};
        NS_TEST_ASSERT_MSG_EQ(m_dequeuedBufferIds.size(),
                              expected.size(),
                              "All queued writes should be issued");
        for (std::size_t i = 0; i < expected.size(); ++i)
        {
            NS_TEST_ASSERT_MSG_EQ(m_dequeuedBufferIds[i],
                                  expected[i],
                                  "Writes should be ordered by rank and then arrival order");
        }
    }

    bool m_acceptRequests;
    std::vector<uint32_t> m_dequeuedBufferIds;
};

} // namespace

/**
 * \ingroup traffic-control-test
 * \ingroup tests
 *
 * \brief DRAM request scheduler test suite
 */
static class DramSchedulerTestSuite : public TestSuite
{
  public:
    DramSchedulerTestSuite()
        : TestSuite("dram-scheduler", UNIT)
    {
        AddTestCase(new DramSchedulerStableWriteOrderTestCase(), TestCase::QUICK);
    }
} g_dramSchedulerTestSuite;
