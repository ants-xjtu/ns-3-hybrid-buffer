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
      echo "unknown parameter: $1"
      echo "usage: $0 [-t|--test testcase] [-b|--base test base dir]"
      exit 1
      ;;
  esac
done

RESULT_BASE="res"
TARGET_DIR="$RESULT_BASE/$TEST_BASE/$TEST_NAME"

echo "------------------------------------------"
echo "configuration: "
echo "  testcase: $TEST_NAME"
echo "  output dir: $TARGET_DIR"
echo "------------------------------------------"

echo "start running NS3 : $TEST_NAME ..."
./ns3 run "$TEST_NAME"

if [ $? -ne 0 ]; then
    echo "NS3 failed, please check your script and parameters."
    exit 1
fi

echo "start processing results..."
python scripts/split-stats.py -t $TEST_NAME -s voq-stats -k port priority
python scripts/split-stats.py -t $TEST_NAME -s packet-read-latency -k port

echo "start ploting..."
echo "ploting queue stats..."
for port in {0..7}
do
  for prio in {0..7}
  do
    if [ -f "voq-stats-$TEST_NAME-port-$port-priority-$prio.csv" ]; then  
      python3 scripts/plot-stats.py \
          -f "voq-stats-$TEST_NAME-port-$port-priority-$prio.csv" \
          -x time \
          -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
          -o "voq-len-port-$port-priority-$prio.png" \
          --title "queue-len-port-$port-priority-$prio"

      python3 scripts/plot-stats.py \
          -f "voq-stats-$TEST_NAME-port-$port-priority-$prio.csv" \
          -x time \
          -y total_dropped_bytes \
          -o "voq-drop-bytes-port-$port-priority-$prio.png" \
          --title "queue-drop-bytes-port-$port-priority-$prio"
      
      python3 scripts/plot-stats.py \
          -f "voq-stats-$TEST_NAME-port-$port-priority-$prio.csv" \
          -x time \
          -y total_dropped_pkts \
          -o "voq-drop-pkts-port-$port-priority-$prio.png" \
          --title "queue-drop-pkts-port-$port-priority-$prio"
    fi
  done
done

echo "ploting mmu stats..."

if [ -f "mmu-stats-$TEST_NAME.csv" ]; then
  python3 scripts/plot-stats.py \
      -f "mmu-stats-$TEST_NAME.csv" \
      -x time \
      -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
      -o mmu-buffer-bytes.png \
      --title mmu-buffer-bytes

  python3 scripts/plot-stats.py \
      -f "mmu-stats-$TEST_NAME.csv" \
      -x time \
      -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
      -o mmu-buffer-pkts.png \
      --title mmu-buffer-pkts

  python3 scripts/plot-stats.py \
      -f "mmu-stats-$TEST_NAME.csv" \
      -x time \
      -y total_dropped_bytes \
      -o mmu-drop-bytes.png \
      --title mmu-drop-bytes

  python3 scripts/plot-stats.py \
      -f "mmu-stats-$TEST_NAME.csv" \
      -x time \
      -y total_dropped_pkts \
      -o mmu-drop-pkts.png \
      --title mmu-drop-pkts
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

echo "ploting write buffer usage..."

if [ -f "wbuffer-usage-$TEST_NAME.csv" ]; then
python3 scripts/plot-stats.py \
    -f "wbuffer-usage-$TEST_NAME.csv" \
    -x time \
    -y allocated_wbuffer_bytes \
    -o wbuffer-usage.png \
    --title wbuffer-usage
fi

if [ -f "wbuffer-throughput-$TEST_NAME.csv" ]; then
python3 scripts/plot-stats.py \
  -f "wbuffer-throughput-$TEST_NAME.csv" \
  -x end \
  -y read_rate write_rate total_rate \
  -o wbuffer-throughput.png \
  --title wbuffer-throughput
fi

echo "ploting port throughput..."
for port in {0..7}
do
  if [ -f "port-throughput-$TEST_NAME-port-$port.csv" ]; then
    python3 scripts/plot-stats.py \
        -f "port-throughput-$TEST_NAME-port-$port.csv" \
        -x end \
        -y send_rate \
        -o "port-$port-throughput.png" \
        --title "port-$port-throughput"
  fi
done

echo "ploting packet read latency..."
for port in {0..7}
do
  if [ -f "packet-read-latency-$TEST_NAME-port-$port.csv" ]; then
    python3 scripts/plot-stats.py \
        -f "packet-read-latency-$TEST_NAME-port-$port.csv" \
        -x time \
        -y delay queuing_delay memory_delay actual_delay \
        -o "packet-read-latency-port-$port.png" \
        --title "packet-read-latency-port-$port"
  fi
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

echo "creating output directory: $TARGET_DIR..."
rm $TARGET_DIR -rf
mkdir -p "$TARGET_DIR"

echo "moving results..."
find . -maxdepth 1 -type f \( -name "*.pcap" -o -name "*.tr" -o -name "*.csv" -o -name "*.plt" -o -name "*.xml" -o -name "*.png" \) -exec mv {} "$TARGET_DIR/" \;

echo "Done! Results have been saved to $TARGET_DIR"