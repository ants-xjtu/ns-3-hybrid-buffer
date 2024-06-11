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
OUTPUT_PREDIR="/home/slyang/tmp-log1/"
OUTPUT_DIR="/home/slyang/tmp-log1/YSL"
ANALYZE_DIR="/home/slyang/tmp-log1/"
SCORE_DIR="/home/slyang/tmp-log1/score"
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
    PROCESS=`ps -ef| grep "hybrid-buffer-test-cdf-star-"|grep -v grep| grep -v PPID| awk '{print $2}'`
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

NORMAL_CDFLOAD=(0.9)
BM_ALGORITHM=("FLOWTYPEORIENTED" "YSL")
HBM_MAPPER=("coch" "chco")
FULLMESHTESTCASE=()
senders=(4 6 8 10 12 14 16 18)
qNum=(1 5 10 15 20 30 40 50 60 70 80 90 100)


# run all test cases under this directory
runall()
{
    # SRC_PRE="hybrid-buffer-test-cdf-star-tc2-05"
    # for src in "$CUR_DIR"/*; do
    #     if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
    #         src_name_ext=$(basename $src)
    #         src_name="${src_name_ext%.*}"
    #         # run this program only when no same program is running
    #         for m in ${HBM_MAPPER[@]}
    #         do
    #             for bm in ${BM_ALGORITHM[@]}
    #             do
    #                 if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-${m}" ]; then
    #                     mkdir -p "${OUTPUT_PREDIR}${bm}/${src_name}-${m}"
    #                     echo "Created directory: ${OUTPUT_PREDIR}${bm}/${src_name}-${m}"
    #                 fi
    #                 cp "${NS3}/switch_HBM_config_${m}.yaml" "${OUTPUT_PREDIR}${bm}/${src_name}-${m}/switch_HBM_config.yaml"
    #                 output_file="${OUTPUT_PREDIR}${bm}/${src_name}-${m}/${src_name}.txt"
    #                 (./ns3 run --cwd="${OUTPUT_PREDIR}${bm}/${src_name}-${m}" "${src_name} --BM=${bm}") > ${output_file} 2>&1 &
    #                 echo "run ${src_name} test in load ${i} and BM ${bm}."
    #                 sleep 1
    #             done
    #         done
    #     fi
    # done

    # move ramulator to outputdir.
    SRC_PRE="hybrid-buffer-test-cdf-star-tc1-05"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            for m in ${HBM_MAPPER[@]}
            do
                for i in ${NORMAL_CDFLOAD[@]}
                do
                    for bm in ${BM_ALGORITHM[@]}
                    do
                        for s in ${senders[@]}
                        do
                            if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}" ]; then
                                mkdir -p "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}"
                                echo "Created directory: ${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}"
                            fi
                            cp "${NS3}/switch_HBM_config_${m}.yaml" "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}/switch_HBM_config.yaml"
                            output_file="${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}/${src_name}.txt"
                            (./ns3 run --cwd="${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}" "${src_name} --CDFFilePath=${CUR_DIR}/../flowsize-cdfs/${CDF_FILENAME} --CDFNormalload=${i} --BM=${bm} --senders=${s}") > ${output_file} 2>&1 &
                            echo "run ${src_name} test in load ${i} and BM ${bm}."
                            sleep 1
                        done
                    done
                done
            done
        fi
    done

    # SRC_PRE="hybrid-buffer-test-cdf-star-tc1-07"
    # for src in "$CUR_DIR"/*; do
    #     if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
    #         src_name_ext=$(basename $src)
    #         src_name="${src_name_ext%.*}"
    #         # run this program only when no same program is running
    #         for m in ${HBM_MAPPER[@]}
    #         do
    #             for i in ${NORMAL_CDFLOAD[@]}
    #             do
    #                 for bm in ${BM_ALGORITHM[@]}
    #                 do
    #                     for s in ${senders[@]}
    #                     do
    #                         for q in ${qNum[@]}
    #                         do
    #                             if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}" ]; then
    #                                 mkdir -p "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}"
    #                                 echo "Created directory: ${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}"
    #                             fi
    #                             cp "${NS3}/switch_HBM_config_${m}.yaml" "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}/switch_HBM_config.yaml"
    #                             output_file="${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}/${src_name}.txt"
    #                             (./ns3 run --cwd="${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}" "${src_name} --CDFFilePath=${CUR_DIR}/../flowsize-cdfs/${CDF_FILENAME} --CDFNormalload=${i} --BM=${bm} --senders=${s} --qNum=${q}") > ${output_file} 2>&1 &
    #                             echo "run ${src_name} test in load ${i} and BM ${bm}."
    #                             sleep 1
    #                         done
    #                     done
    #                 done
    #             done
    #         done
    #     fi
    # done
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
    # move ramulator io outputdir.
    # SRC_PRE="hybrid-buffer-test-cdf-star-tc1-05"
    # for src in "$CUR_DIR"/*; do
    #     if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
    #         src_name_ext=$(basename $src)
    #         src_name="${src_name_ext%.*}"
    #         # run plot only when no same program is running
    #         for m in ${HBM_MAPPER[@]}
    #         do
    #             for i in ${NORMAL_CDFLOAD[@]}
    #             do
    #                 for bm in ${BM_ALGORITHM[@]}
    #                 do
    #                     echo ${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}
    #                     if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}" ]; then
    #                         continue
    #                     fi
    #                     python3 hb-plot.py "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}"
    #                 done
    #             done
    #         done
    #     fi
    # done

    # SRC_PRE="hybrid-buffer-test-cdf-star-tc2-05"
    # for src in "$CUR_DIR"/*; do
    #     if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
    #         src_name_ext=$(basename $src)
    #         src_name="${src_name_ext%.*}"
    #         # run this program only when no same program is running
    #         for m in ${HBM_MAPPER[@]}
    #         do
    #             for bm in ${BM_ALGORITHM[@]}
    #             do
    #                 if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-${m}" ]; then
    #                     continue
    #                 fi
    #                 python3 hb-plot.py "${OUTPUT_PREDIR}${bm}/${src_name}-${m}"
    #             done
    #         done
    #     fi
    # done

    SRC_PRE="hybrid-buffer-test-cdf-star-tc1-07"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            for m in ${HBM_MAPPER[@]}
            do
                for i in ${NORMAL_CDFLOAD[@]}
                do
                    for bm in ${BM_ALGORITHM[@]}
                    do
                        for s in ${senders[@]}
                        do
                            for q in ${qNum[@]}
                            do
                                if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}" ]; then
                                    continue
                                fi
                                python3 hb-plot.py "${OUTPUT_PREDIR}${bm}/${src_name}-load-${i}-${m}-${s}-${q}"
                            done
                        done
                    done
                done
            done
        fi
    done
}

analyzeBm()
{
    cd $PLOT_DIR
    SRC_PRE="hybrid-buffer-test-cdf-star-tc2-05"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            # run this program only when no same program is running
            for m in ${HBM_MAPPER[@]}
            do
                for bm in ${BM_ALGORITHM[@]}
                do
                    if [ ! -d "${OUTPUT_PREDIR}${bm}/${src_name}-${m}" ]; then
                        continue
                    fi
                    python3 analyze-bm-result.py "${OUTPUT_PREDIR}${bm}/${src_name}-${m}"
                done
            done
        fi
    done

}

analyzeXml()
{
    cd $PLOT_DIR
    SRC_PRE="hybrid-buffer-test-cdf-symmetric-star-tc2-0"
    for src in "$CUR_DIR"/*; do
        if [[ "$src" == *"$SRC_PRE"*".cc" ]]; then
            src_name_ext=$(basename $src)
            src_name="${src_name_ext%.*}"
            for i in ${NORMAL_CDFLOAD[@]}
            do
                # run this program only when no same program is running
                if [ ! -d "${OUTPUT_DIR}/${src_name}-load-${i}" ]; then
                    continue
                fi 
                echo "analyze ${OUTPUT_PREDIR}"HW"/${src_name}-load-${i}"
                echo "analyze ${OUTPUT_PREDIR}"FLOWTYPEORIENTED"/${src_name}-load-${i}"
                python3 analyze-xml-and-plot.py "${OUTPUT_PREDIR}"HW"/${src_name}-load-${i}" "${OUTPUT_PREDIR}"FLOWTYPEORIENTED"/${src_name}-load-${i}" > "${OUTPUT_DIR}/${src_name}-load-${i}/analyzeXml_result.txt"
            done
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
