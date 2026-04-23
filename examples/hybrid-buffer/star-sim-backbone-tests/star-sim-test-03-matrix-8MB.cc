/*
 * Copyright (c) 2026
 */

#include "star-sim-test-03-matrix-common.h"

namespace
{

constexpr char kSimName[] = "star-sim-test-03-matrix-8MB";
constexpr uint32_t kSramBufferNum = 32 << 10;

} // namespace

namespace ns3
{

namespace hb
{
NS_LOG_COMPONENT_DEFINE("HybridBufferStarSimMatrix8MB");

} // namespace hb
} // namespace ns3

int
main(int argc, char* argv[])
{
    return ns3::hb::matrixtest::RunStarSimMatrixScenario(argc, argv, kSimName, kSramBufferNum);
}
