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
OUTPUT_DIR="/home/slyang/tmp-log/FlowTypeOriented"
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
    echo "runall: run all the test file."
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

NORMAL_CDFLOAD=(0.3 0.6 0.9)
FULLMESHTESTCASE=()

# run all test cases under this directory
runall()
{
    # move ramulator to outputdir.
    SRC_PRE="hybrid-buffer-test-cdf-symmetric-star-tc2-03"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            for i in ${NORMAL_CDFLOAD[@]}
            do
                if [ ! -d "${OUTPUT_DIR}/${src_name}-load-${i}" ]; then
                    mkdir -p "${OUTPUT_DIR}/${src_name}-load-${i}"
                    echo "Created directory: ${OUTPUT_DIR}/${src_name}-load-${i}"
                fi
                cp "${NS3}/switch_HBM_config.yaml" "${OUTPUT_DIR}/${src_name}-load-${i}/switch_HBM_config.yaml"
                output_file="${OUTPUT_DIR}/${src_name}-load-${i}/${src_name}.txt"
                (./ns3 run --cwd="${OUTPUT_DIR}/${src_name}-load-${i}" "${src_name} --CDFFilePath=${CUR_DIR}/../flowsize-cdfs/${CDF_FILENAME} --CDFNormalload=${i}") > ${output_file} 2>&1 &
                echo "run ${src_name} test."
                sleep 1
            done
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
    # move ramulator to outputdir.
    SRC_PRE="hybrid-buffer-test-cdf-symmetric-star-"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            if [[ $(ps aux | grep ${src_name_ext} | grep -v grep | wc -l) -eq 0 ]]; then
                if [ ! -d "${OUTPUT_DIR}/${src_name}" ]; then
                    continue
                fi
                python3 hb-plot.py "${OUTPUT_DIR}/${src_name}"
            fi
        fi
    done

}

analyzeBm()
{
    cd $PLOT_DIR
    SRC_PRE="hybrid-buffer-test-cdf-symmetric-star-"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            if [[ $(ps aux | grep ${src_name_ext} | grep -v grep | wc -l) -eq 0 ]]; then
                if [ ! -d "${OUTPUT_DIR}/${src_name}" ]; then
                    continue
                fi 
                echo "analyze ${OUTPUT_DIR}/${src_name}"
                python3 analyze-bm-result.py "${OUTPUT_DIR}/${src_name}" > "${OUTPUT_DIR}/${src_name}/analyzeBm_result.txt"
            fi
        fi
    done

}

analyzeXml()
{
    cd $PLOT_DIR
    SRC_PRE="hybrid-buffer-test-cdf-symmetric-star-"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            if [ ! -d "${OUTPUT_DIR}/${src_name}" ]; then
                continue
            fi 
            echo "analyze ${OUTPUT_DIR}/${src_name}"
            python3 get-result.py "${OUTPUT_DIR}/${src_name}" > "${OUTPUT_DIR}/${src_name}/analyzeXml_result.txt"
        fi
    done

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
analyzeXml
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
