#!/bin/bash

TEST_NAME="star-sim-test-01"
TEST_BASE="star-sim-test"
TEST_BM="DT-EVICT"
TOPOLOGY_YAML=""

while [[ $# -gt 0 ]]; do
  case $1 in
    -t|--test)
      TEST_NAME="$2"
      shift 2
      ;;
    -b|--base)
      TEST_BASE="$2"
      shift 2
      ;;
    --bm)
      TEST_BM="$2"
      shift 2
      ;;
    --topology-yaml)
      TOPOLOGY_YAML="$2"
      shift 2
      ;;
    *)
      echo "unknown parameter: $1"
      echo "usage: $0 [-t|--test testcase] [-b|--base test base dir]"
      exit 1
      ;;
  esac
done

if [ -z "$TOPOLOGY_YAML" ]; then
  case "$TEST_NAME" in
    star-sim-test-01)
      TOPOLOGY_YAML="examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar6Host.yaml"
      ;;
    star-sim-test-02)
      TOPOLOGY_YAML="examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar9Host.yaml"
      ;;
    star-sim-test-03)
      TOPOLOGY_YAML="examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar8Host.yaml"
      ;;
  esac
fi

RESULT_BASE="res"
TARGET_DIR="$RESULT_BASE/$TEST_BASE/$TEST_NAME/${TEST_BM^^}"

echo "------------------------------------------"
echo "configuration: "
echo "  testcase: $TEST_NAME"
echo "  bm: ${TEST_BM^^}"
echo "  topology yaml: ${TOPOLOGY_YAML:-<none>}"
echo "  output dir: $TARGET_DIR"
echo "------------------------------------------"

echo "start running NS3 : $TEST_NAME ..."
if [ -n "$TOPOLOGY_YAML" ]; then
  ./ns3 run "$TEST_NAME" -- --bm="${TEST_BM^^}" --TopologyYaml="$TOPOLOGY_YAML"
else
  ./ns3 run "$TEST_NAME" -- --bm="${TEST_BM^^}"
fi

if [ $? -ne 0 ]; then
    echo "NS3 failed, please check your script and parameters."
    exit 1
fi

echo "start processing results..."
python scripts/split-stats.py -t $TEST_NAME -s voq-stats -k port priority
python scripts/split-stats.py -t $TEST_NAME -s packet-read-latency -k port
python scripts/split-stats.py -t $TEST_NAME -s packet-admin -k port
python scripts/split-stats.py -t $TEST_NAME -s egress-buffer-usage -k port
python scripts/split-stats.py -t $TEST_NAME -s port-tx-complete -k port

echo "start ploting..."
echo "ploting queue stats..."
for file in voq-stats-"$TEST_NAME"-port-*-priority-*.csv
do
  # 检查文件是否存在（防止通配符未匹配到文件时循环运行一次）
  [ -e "$file" ] || continue

  echo "Processing $file..."

  # 从文件名中提取 port 和 priority，用于输出文件名和标题
  # 假设格式为: voq-stats-NAME-port-0-priority-7.csv
  PORT=$(echo "$file" | sed -E "s/.*-port-([0-9]+)-.*/\1/")
  PRIO=$(echo "$file" | sed -E "s/.*-priority-([0-9]+)\.csv/\1/")

  # 定义基础输出名称
  BASE_OUT="port-${PORT}-priority-${PRIO}"

  # 1. 画数据包缓存图 (pkts)
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
      -o "voq-buffered-pkts-${BASE_OUT}.png" \
      --title "voq-buffered-pkts-${BASE_OUT}"

  # 2. 画字节缓存图 (bytes)
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
      -o "voq-buffered-bytes-${BASE_OUT}.png" \
      --title "voq-buffered-bytes-${BASE_OUT}"

  # 3. 画丢包字节图 (dropped_bytes)
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y total_dropped_bytes \
      -o "voq-drop-bytes-${BASE_OUT}.png" \
      --title "voq-drop-bytes-${BASE_OUT}"
  
  # 4. 画丢包个数图 (dropped_pkts)
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y total_dropped_pkts \
      -o "voq-drop-pkts-${BASE_OUT}.png" \
      --title "voq-drop-pkts-${BASE_OUT}"

done

echo "ploting tm stats..."

if [ -f "tm-stats-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
      -f "tm-stats-$TEST_NAME.csv" \
      -x time \
      -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
      -o tm-buffer-bytes.png \
      --title tm-buffer-bytes

  python3 scripts/plot-stats.py \
      -f "tm-stats-$TEST_NAME.csv" \
      -x time \
      -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
      -o tm-buffer-pkts.png \
      --title tm-buffer-pkts

  python3 scripts/plot-stats.py \
      -f "tm-stats-$TEST_NAME.csv" \
      -x time \
      -y total_dropped_bytes \
      -o tm-drop-bytes.png \
      --title tm-drop-bytes

  python3 scripts/plot-stats.py \
      -f "tm-stats-$TEST_NAME.csv" \
      -x time \
      -y total_dropped_pkts \
      -o tm-drop-pkts.png \
      --title tm-drop-pkts
fi

echo "ploting sram buffer usage..."

if [ -f "sram-buffer-usage-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
    -f "sram-buffer-usage-$TEST_NAME.csv" \
    -x time \
    -y allocated_sram_bytes \
    -o sram-usage.png \
    --title sram-usage
fi

if [ -f "sram-throughput-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
    -f "sram-throughput-$TEST_NAME.csv" \
    -x end \
    -y read_rate write_rate total_rate \
    -o sram-throughput.png \
    --title sram-throughput
fi

echo "ploting dram buffer usage..."

if [ -f "dram-buffer-usage-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
    -f "dram-buffer-usage-$TEST_NAME.csv" \
    -x time \
    -y allocated_dram_bytes \
    -o dram-usage.png \
    --title dram-usage
fi

if [ -f "dram-throughput-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
    -f "dram-throughput-$TEST_NAME.csv" \
    -x end \
    -y read_rate write_rate total_rate \
    -o dram-throughput.png \
    --title dram-throughput
fi

echo "ploting wcache usage..."

if [ -f "wcache-usage-$TEST_NAME.csv" ]; then
python3 scripts/plot-stats.py \
    -f "wcache-usage-$TEST_NAME.csv" \
    -x time \
    -y allocated_wbuffer_bytes \
    -o wcache-usage.png \
    --title wcache-usage
fi

if [ -f "wcache-throughput-$TEST_NAME.csv" ]; then
python3 scripts/plot-stats.py \
  -f "wcache-throughput-$TEST_NAME.csv" \
  -x end \
  -y read_rate write_rate total_rate \
  -o wcache-throughput.png \
  --title wcache-throughput
fi

echo "ploting port throughput..."
for file in port-throughput-"$TEST_NAME"-port-*.csv
do
  # 检查文件是否存在，防止通配符未匹配到文件
  [ -e "$file" ] || continue

  echo "Processing throughput file: $file"

  # 从文件名中提取 port 号
  # 假设格式为: port-throughput-MYTEST-port-0.csv
  # 使用 sed 匹配最后一个 "-port-" 之后的数字
  PORT=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")

  # 执行画图脚本
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x end \
      -y send_rate \
      -o "port-${PORT}-throughput.png" \
      --title "port-${PORT}-throughput"

done

echo "ploting packet read latency..."
for file in packet-read-latency-"$TEST_NAME"-port-*.csv
do
  # 检查文件是否存在，防止通配符未匹配到文件
  [ -e "$file" ] || continue

  echo "Processing latency file: $file"

  # 从文件名中提取端口号 (PORT)
  # 使用 sed 匹配最后一个 "-port-" 之后的数字
  PORT=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")

  # 执行画图脚本，绘制多维延迟指标
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y delay queuing_delay memory_delay actual_delay \
      -o "packet-read-latency-port-${PORT}.png" \
      --title "packet-read-latency-port-${PORT}"

done

echo "ploting dram scheduler..."
if [ -f "dram-scheduler-stats-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
    -f "dram-scheduler-stats-$TEST_NAME.csv" \
    -x time \
    -y recv_write_bytes recv_write_pkts issue_write_bytes issue_write_pkts cancel_write_bytes cancel_write_pkts recv_read_bytes recv_read_pkts issue_read_bytes issue_read_pkts forward_read_bytes forward_read_pkts \
    -o "dram_scheduler-stats.png" \
    --title "dram_scheduler-stats"
fi

echo "ploting egress port buffer..."
for file in egress-buffer-usage-"$TEST_NAME"-port-*.csv
do
  # 检查文件是否存在，防止通配符未匹配到文件
  [ -e "$file" ] || continue

  echo "Processing latency file: $file"

  # 从文件名中提取端口号 (PORT)
  # 使用 sed 匹配最后一个 "-port-" 之后的数字
  PORT=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")

  # 执行画图脚本，绘制多维延迟指标
  python3 scripts/plot-stats.py \
      -f "$file" \
      -x time \
      -y egress_buffer_usage \
      -o "egress-buffer-usage-port-${PORT}.png" \
      --title "egress-buffer-usage-port-${PORT}"

done

echo "creating output directory: $TARGET_DIR..."
rm $TARGET_DIR -rf
mkdir -p "$TARGET_DIR"

echo "moving results..."
find . -maxdepth 1 -type f \( -name "*.pcap" -o -name "*.tr" -o -name "*.csv" -o -name "*.plt" -o -name "*.xml" -o -name "*.png" \) -exec mv {} "$TARGET_DIR/" \;

echo "Done! Results have been saved to $TARGET_DIR"
