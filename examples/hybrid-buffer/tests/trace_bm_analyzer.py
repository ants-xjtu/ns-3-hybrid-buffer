#!/usr/bin/env python3

# Analyse the burst absorbing, and loss ratio from the bm-result file.
# Author: Guangyu Peng

import collections
import pandas as pd

QueueResult = collections.namedtuple(
    'QueueResult', ['max_burst_len', 'loss_ratio'])

def analyze_single_queue(filepath, port, priority, queue,
                         start_time=None, end_time=None):
    """Analyze the burst performance of a queue from the bm-result file.
    
    Args:
        filepath: path of the bm-result file
        port: port id of the queue
        priority: priority id of the queue
        queue: queue id of the queue
        start_time: if set not None, only check records after start time(s)
        end_time: if set not None, only check records before end_time(s)
    
    Returns:
        A namedtuple("max_burst_len, loss_ratio").

    Example:
        bm_reuslt = analyze_single_queue("bm-result-xx.csv", 0, 0, 0, 0.001)
        max_burst = bm_result.max_burst_len
        loss_ratio = bm_result.loss_ratio
    """
    # QueueResult = collections.namedtuple(
    #     'QueueResult', ['max_burst_len', 'loss_ratio'])
    
    bm_df = pd.read_csv(filepath)
    queue_df = bm_df[(bm_df['port']==port) &
                     (bm_df['priority']==priority) &
                     (bm_df['qIndex']==queue)]
    if start_time:
        queue_df = queue_df[(queue_df['time'] > start_time)]
    if end_time:
        queue_df = queue_df[(queue_df['time'] <= end_time)]
    queue_df = queue_df.reset_index(drop=True)
    queue_drop_df = queue_df[queue_df['result']==2]
        
    # Get the max queue length before drop
    q_first_drop = queue_drop_df.head(1)
    drop_index = queue_df.index[-1]
    if q_first_drop.shape[0] > 0:
        drop_index = q_first_drop.index[0]
    q_before_drop = queue_df.iloc[:drop_index+1]
    max_burst_len = q_before_drop['qUsed'].max()

    # print(queue_df)
    # print(q_before_drop)

    # Get the loss ratio
    total_num = queue_df.shape[0]
    drop_num = queue_drop_df.shape[0]
    loss_ratio = drop_num / total_num

    result = QueueResult(max_burst_len, loss_ratio)
    # print(result)
    return result

if __name__ == '__main__':
    # analyze_single_queue("/home/gypeng/research/hb-dt-exp/"
    #                      "customize-medium-load/hybrid-buffer-test4-tc1-01/"
    #                      "bm-result-test4-tc1-01-HW.csv",
    #                      0, 0, 0, 0.009, 0.012)
    pass