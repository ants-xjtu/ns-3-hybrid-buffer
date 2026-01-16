#!/bin/bash

TEST_NAME="star-sim-test-02"
TEST_BASE="star-sim-test"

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
    *)
      echo "未知参数: $1"
      echo "用法: $0 [-t 测试名] [-o 输出目录]"
      exit 1
      ;;
  esac
done

RESULT_BASE="res"
TARGET_DIR="$RESULT_BASE/$TEST_BASE/$TEST_NAME"

echo "------------------------------------------"
echo "配置信息："
echo "  测试案例: $TEST_NAME"
echo "  输出目录: $TARGET_DIR"
echo "------------------------------------------"

# --- 4. 运行 NS3 程序 ---
echo "开始运行 NS3 模拟: $TEST_NAME ..."
# 假设运行命令格式为 ./ns3 run "scratch-name --arg=value"
# 如果您的运行方式不同，请修改此处
./ns3 run "$TEST_NAME"

if [ $? -ne 0 ]; then
    echo "NS3 运行失败，请检查脚本或参数。"
    exit 1
fi

echo "正在处理实验结果"
python scripts/split-stats.py -t $TEST_NAME -s voq-stats -k port priority
python scripts/split-stats.py -t $TEST_NAME -s packet-read-latency -k port

echo "正在绘制图像"
echo "ploting queue stats..."
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-0-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-0-priority-4.png --title queue-len-port-0-priority-4 
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-1-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-1-priority-4.png --title queue-len-port-1-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-2-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-2-priority-4.png --title queue-len-port-2-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-3-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-3-priority-4.png --title queue-len-port-3-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-4-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-4-priority-4.png --title queue-len-port-4-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-5-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-5-priority-4.png --title queue-len-port-5-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-6-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-6-priority-4.png --title queue-len-port-6-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-7-priority-4.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o voq-len-port-7-priority-4.png --title queue-len-port-7-priority-4

python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-0-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-0-priority-4.png --title queue-drop-bytes-port-0-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-1-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-1-priority-4.png --title queue-drop-bytes-port-1-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-2-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-2-priority-4.png --title queue-drop-bytes-port-2-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-3-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-3-priority-4.png --title queue-drop-bytes-port-3-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-4-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-4-priority-4.png --title queue-drop-bytes-port-4-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-5-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-5-priority-4.png --title queue-drop-bytes-port-5-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-6-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-6-priority-4.png --title queue-drop-bytes-port-6-priority-4
python scripts/plot-stats.py -f "voq-stats-$TEST_NAME-port-7-priority-4.csv" -x time -y total_dropped_bytes -o voq-drop-port-7-priority-4.png --title queue-drop-bytes-port-7-priority-4

echo "ploting mmu stats..."
python scripts/plot-stats.py -f "mmu-stats-$TEST_NAME.csv" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes -o mmu-buffer-bytes.png --title mmu-buffer-bytes
python scripts/plot-stats.py -f "mmu-stats-$TEST_NAME.csv" -x time -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts -o mmu-buffer-pkts.png --title mmu-buffer-pkts
python scripts/plot-stats.py -f "mmu-stats-$TEST_NAME.csv" -x time -y total_dropped_bytes -o mmu-drop-bytes.png --title mmu-drop-bytes
python scripts/plot-stats.py -f "mmu-stats-$TEST_NAME.csv" -x time -y total_dropped_pkts -o mmu-drop-pkts.png --title mmu-drop-pkts

echo "ploting sram buffer usage..."
python scripts/plot-stats.py -f "sram-buffer-usage-$TEST_NAME.csv" -x time -y allocated_sram_bytes -o sram-usage.png --title sram-usage
python scripts/plot-stats.py -f "sram-throughput-$TEST_NAME.csv" -x end -y read_rate write_rate total_rate -o sram-throughput.png --title sram-throughput

echo "ploting dram buffer usage..."
python scripts/plot-stats.py -f "dram-buffer-usage-$TEST_NAME.csv" -x time -y allocated_dram_bytes -o dram-usage.png --title dram-usage
python scripts/plot-stats.py -f "dram-throughput-$TEST_NAME.csv" -x end -y read_rate write_rate total_rate -o dram-throughput.png --title dram-throughput

echo "ploting sram buffer usage..."
python scripts/plot-stats.py -f "wbuffer-usage-$TEST_NAME.csv" -x time -y allocated_wbuffer_bytes -o wbuffer-usage.png --title wbuffer-usage
python scripts/plot-stats.py -f "wbuffer-throughput-$TEST_NAME.csv" -x end -y read_rate write_rate total_rate -o wbuffer-throughput.png --title wbuffer-throughput

echo "ploting port throughput..."
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-0.csv" -x end -y send_rate -o port-0-throughput.png --title port-0-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-1.csv" -x end -y send_rate -o port-1-throughput.png --title port-1-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-2.csv" -x end -y send_rate -o port-2-throughput.png --title port-2-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-3.csv" -x end -y send_rate -o port-3-throughput.png --title port-3-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-4.csv" -x end -y send_rate -o port-4-throughput.png --title port-4-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-5.csv" -x end -y send_rate -o port-5-throughput.png --title port-5-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-6.csv" -x end -y send_rate -o port-6-throughput.png --title port-6-throughput
python scripts/plot-stats.py -f "port-throughput-$TEST_NAME-port-7.csv" -x end -y send_rate -o port-7-throughput.png --title port-7-throughput

echo "ploting packet read latency..."
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-0.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-0.png --title packet-read-latency-port-0
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-1.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-1.png --title packet-read-latency-port-1
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-2.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-2.png --title packet-read-latency-port-2
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-3.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-3.png --title packet-read-latency-port-3
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-4.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-4.png --title packet-read-latency-port-4
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-5.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-5.png --title packet-read-latency-port-5
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-6.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-6.png --title packet-read-latency-port-6
python scripts/plot-stats.py -f "packet-read-latency-$TEST_NAME-port-7.csv" -x time -y delay queuing_delay memory_delay actual_delay -o packet-read-latency-port-7.png --title packet-read-latency-port-7

echo "正在创建结果目录: $TARGET_DIR"
rm $TARGET_DIR -rf
mkdir -p "$TARGET_DIR"

# 假设结果文件生成在当前目录（如 .pcap, .tr, .csv 等）
# 您可以根据需要调整匹配的文件后缀
echo "正在移动结果文件..."
# 排除脚本本身和目录，移动其他新生成的文件
# 这里以常见的 ns3 输出后缀为例，或者移动所有非脚本文件
find . -maxdepth 1 -type f \( -name "*.pcap" -o -name "*.tr" -o -name "*.csv" -o -name "*.plt" -o -name "*.xml" -o -name "*.png" \) -exec mv {} "$TARGET_DIR/" \;

echo "任务完成！结果已存至 $TARGET_DIR"