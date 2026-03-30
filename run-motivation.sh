#!/bin/bash

# 1. 定义关联数组：为每个 TEST 指定特定的 BM 集合
declare -A TEST_CONFIG

TEST_CONFIG["star-sim-test-04"]="DT-EVICT DT-1S DT-2S DT-3S DT-SPILL BBM"
TEST_CONFIG["star-sim-test-05"]="DT-EVICT DT-SMALL-SRAM DT-LARGE-SRAM DT-SPILL BBM"
TEST_CONFIG["star-sim-test-06"]="DT-EVICT DT-1S DT-SPILL BBM"
TEST_CONFIG["star-sim-test-07"]="DT-EVICT DT-1S DT-SPILL BBM"

# 2. 基础目录名
BASE_DIR="star-sim-test"

# 3. 遍历关联数组的键（即所有的 TEST 名称）
for TEST in "${!TEST_CONFIG[@]}"
do
  # 获取当前 TEST 对应的 BM 字符串，并转换为数组
  BMS=${TEST_CONFIG[$TEST]}
  
  for BM in $BMS
  do
    echo ">>>> Processing: Test=$TEST, BM=$BM <<<<"
    
    # 执行原脚本
    ./run-and-plot.sh -t "$TEST" -b "$BASE_DIR" --bm "$BM"
    
    echo ">>>> Finished: $TEST with $BM <<<<"
    echo ""
  done
done

echo "Start analysing merged results for all scenes..."
./run-scene-analysis.sh -b "$BASE_DIR"

echo "All tasks completed."
