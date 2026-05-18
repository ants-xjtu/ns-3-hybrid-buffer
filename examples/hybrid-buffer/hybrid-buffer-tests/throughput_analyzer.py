#!/usr/bin/env python3

# Analyze the port throughput from port-throughput file,
# and the queue throughput from queue-throughput file.
# Author: Guangyu Peng

import pandas as pd

def analyze_port_queue_throughput(filepath, start_time=None, end_time=None):
    """Analyze a csv file of port-throughput or a csv file of queue-throughput
    
    Args:
        filepath: path of the port-throughput/queue-throughput csv file
        start_time: if set not None, only check records after start time(s)
        end_time: if set not None, only check records before end_time(s)
    
    Returns:
        the average port/queue throughput (bps).
    
    Example:
        avg_port_rate = analyze_port_queue_throughput(
            "port-throughput-xx.csv", 0.05, 1.0)
        avg_queue_rate = analyze_port_queue_throughput(
            "queue-throughput-xx.csv", 0.05, 1.0)
    """

    df = pd.read_csv(filepath)
    if start_time:
        df = df[(df['start'] > start_time)]
    if end_time:
        df = df[(df['start'] <= end_time)]
    return df['sendRate'].mean()
    
if __name__ == '__main__':
    # port_rate = analyze_port_queue_throughput(
    #     "/home/gypeng/research/hb-dt-exp/customize-medium-load/"
    #     "hybrid-buffer-test4-tc1-01/port-throughput-test4-tc1-01-AHW-p0.csv",
    #     0.001, 0.018)
    # print(port_rate)
    # queue_rate = analyze_port_queue_throughput(
    #     "/home/gypeng/research/hb-dt-exp/l1-dt-test/level1-dt-test-tc1-01/"
    #     "queue-throughput-l1dt-tc1-01-AL1DT_ideal-p0-pri0-q0.csv",
    #     0.002, 0.007
    # )
    # print(queue_rate)
    pass
