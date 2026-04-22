#!/bin/bash

if [ $# -lt 1 ]
then
  echo "缺少输入参数: "
  exit 1
fi

if [ $# == 2 ]
then
  testcase=$2
fi

NS3="$(pwd)/../../.."
CUR_DIR="$(pwd)"
OUTPUT_DIR="/home/slyang/tmp-log/HW"
ANALYZE_DIR="/home/slyang/tmp-log/"
SCORE_DIR="/home/slyang/tmp-log/score"
PLOT_DIR="$CUR_DIR/analysis"
CDF_FILENAME="ms_search.csv"

if [ ! -d "$OUTPUT_DIR" ]; then
    mkdir $OUTPUT_DIR
fi

# BM algorithms
BM_HW=0

cd $NS3

# echo help
echohelp()
{
    echo "help: echo some help info for this script."
    echo "runall: run the temporary 8x8x16 pure-SRAM 2MB and 256MB scenarios."
    echo "clean: clean all the file in the output dir."
    echo "kill: kill all hybrid-buffer-test process."
}

# kill all the test file
killfunc()
{
    PROCESS=`ps -ef| grep "hybrid-buffer-test"|grep -v grep| grep -v PPID| awk '{print $2}'`
    for i in $PROCESS
    do
    echo "Kill the process "hybrid-buffer-test" with PPID $i"
    kill -9 $i
    done
}

# clean all the File
cleanFile()
{
    rm -rf $OUTPUT_DIR/*.xml
    rm -rf $OUTPUT_DIR/*.csv
    rm -rf $OUTPUT_DIR/*.txt
    echo "clean all the output file."
}

MULTICAST_PKTSIZE=(1500 9600)
FULLMESHTESTCASE=()
RUNALL_TESTCASES=(
    "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-2mb"
    "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-256mb"
)

# run all test cases under this directory
runall()
{
    for src_name in "${RUNALL_TESTCASES[@]}"; do
        src="${CUR_DIR}/${src_name}.cc"
        if [ ! -f "${src}" ]; then
            echo "Skip missing testcase source: ${src}"
            continue
        fi

        # run this program only when no same program is running
        if [[ $(ps aux | grep "${src_name}" | grep -v grep | wc -l) -eq 0 ]]; then
            if [ ! -d "${OUTPUT_DIR}/${src_name}" ]; then
                mkdir -p "${OUTPUT_DIR}/${src_name}"
                echo "Created directory: ${OUTPUT_DIR}/${src_name}"
            fi
            cp "${NS3}/switch_HBM_config.yaml" "${OUTPUT_DIR}/${src_name}/switch_HBM_config.yaml"
            output_file="${OUTPUT_DIR}/${src_name}/${src_name}.txt"
            (./ns3 run --cwd="${OUTPUT_DIR}/${src_name}" "${src_name} --SelfTest=0") > ${output_file} 2>&1 &
            echo "run ${src_name} test."
            sleep 1
        fi
    done
}

RmScoreNotRelatedFile()
{
  cd $OUTPUT_DIR
  ls |grep -v "bm-result\|queue-throughput" |xargs rm -f
}

Score()
{
  cd $PLOT_DIR
  python3 get-score.py 
}

run()
{
  output_file="${OUTPUT_DIR}/$testcase.txt"
  (./ns3 run --cwd=$OUTPUT_DIR "$testcase") > ${output_file} 2>&1 &
}

plotAll()
{
    cd $PLOT_DIR
    python3 hb-plot.py
}

analyzeBm()
{
    cd $PLOT_DIR
    python3 analyze-bm-result.py > $ANALYZE_DIR/analyze_result.txt
}

showrun()
{
  PROCESS=`ps -ef| grep "hybrid-buffer-test"|grep -v grep| grep -v PPID| awk '{print $8}'`
  for i in $PROCESS
  do
    if [[ $i != "python3" ]]
    then
      echo "Runnning Testcase: "$i
    fi
  done
}

if [ $1 == "help" ]
then
echohelp
fi

if [ $1 == "clean" ]
then
cleanFile
fi

if [ $1 == "kill" ]
then
killfunc
fi

if [ $1 == "runall" ]
then
runall
fi

if [ $1 == "plotall" ]
then
plotAll
fi

if [ $1 == "analyze" ]
then
plotAll
analyzeBm
fi

if [ $1 == "run" ]
then
run
fi

if [ $1 == "show" ]
then
showrun
fi

if [ $1 == "rmscore" ]
then
RmScoreNotRelatedFile
fi

if [ $1 == "score" ]
then
Score
fi
