#!/bin/bash

# 定义需要遍历的列表
TESTS=("star-sim-test-01" "star-sim-test-02" "star-sim-test-03")
BMS=("DT-EVICT" "DT-SPILL" "OCCAMY" "PUSHOUT" "BBM" )

# 基础目录名（作为 -b 参数传递）
BASE_DIR="star-sim-test"

for TEST in "${TESTS[@]}"
do
  for BM in "${BMS[@]}"
  do
    echo ">>>> Processing: Test=$TEST, BM=$BM <<<<"
    
    # 直接调用原脚本，传递测试名、基础目录和 BM 类型
    ./run-and-plot.sh -t "$TEST" -b "$BASE_DIR" --bm "$BM"
    
    echo ">>>> Finished: $TEST with $BM <<<<"
    echo ""
  done
done

echo "All tasks completed."
