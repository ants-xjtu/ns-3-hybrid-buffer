#!/usr/bin/python3

import os.path
import numpy as np

nPort = 64
nPrio = 4
nQueue = 8

tcscene = 13
tccases = 30
tcsubcs = 30

KB = 1024
MB = KB * 1024
GB = MB * 1024
Gbps = 1000*1000*1000
ns = 1000*1000*1000

data_dir = f'/home/slyang/tmp-log/'
comp_algs = ['HW']
bm_result_pre = f'/bm-result-test3-'
qth_file_pre = f'/queue-throughput-test3-'

# test-case-id: [(port, priority, queue)...]
congested_flows = {
    'tc2-02': set([(0, 1, 4)]),
    'tc2-03': set([(0, 0, 0)]),
    'tc4-01': set([(0, 0, 0)]),
    'tc4-02': set([(port, 1, 4) for port in range(4)]),
    'tc4-03': set([(port, 0, 0) for port in range(4)]),
    'tc4-04': set([(port, 0, 0) for port in range(3)]),
    'tc6-01-01': set([(0, 1, 4)]),
    'tc6-01-02': set([(0, 1, 4)]),
    'tc6-01-03': set([(0, 1, 4)]),
    'tc6-02-01': set([(0, 0, 0)]),
    'tc6-02-02': set([(0, 0, 0)]),
    'tc6-02-03': set([(0, 0, 0)]),
    'tc8-01-01': set([(0, 0, 0)]),
    'tc8-01-02': set([(0, 0, 0)]),
    'tc8-02': set([(port, 1, 4) for port in range(5)]),
    'tc8-07-01': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-02': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-03': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-04': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-05': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-06': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-07-07': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-08-01': set([(port, 0, 1) for port in range(2, 20)]),
    'tc8-08-02': set([(port, 0, 1) for port in range(2, 20)]),
    'tc8-08-03': set([(port, 0, 1) for port in range(2, 20)]),
    'tc8-08-04': set([(port, 0, 1) for port in range(2, 20)]),
    'tc8-09-01': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-09-02': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-09-03': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-09-04': set([(port, 0, 0) for port in range(2, 20)]),
    'tc8-10-01': set([(port, 1, 0) for port in range(2, 20)]),
    'tc8-10-02': set([(port, 1, 0) for port in range(2, 20)]),
    'tc8-10-03': set([(port, 1, 0) for port in range(2, 20)]),
    'tc8-10-04': set([(port, 1, 0) for port in range(2, 20)]),
    'tc8-11-01': set([(port, 0, 0) for port in range(20)]),
    'tc8-11-02': set([(port, 0, 0) for port in range(12)]),
    'tc8-11-03': set([(port, 1, 4) for port in range(20)]),
    'tc8-11-04': set([(port, 0, 0) for port in range(10)] + [(port, 1, 4) for port in range(10, 20)]),
    'tc8-12-01': set([(port, 0, 0) for port in range(20)]),
    'tc8-12-02': set([(port, 1, 4) for port in range(20)]),
    'tc8-12-03': set([(port, 0, 0) for port in range(10)] + [(port, 1, 4) for port in range(10, 20)]),
    'tc8-13-01': set([(port, 0, 0) for port in range(20)]),
    'tc8-13-02': set([(port, 1, 4) for port in range(20)]),
    'tc8-13-03': set([(port, 0, 0) for port in range(10)] + [(port, 1, 4) for port in range(10, 20)]),
    'tc10-01': set([(port, 0, 0) for port in range(20)]),
    'tc10-02': set([(port, 0, 0) for port in range(20)]),
    'tc10-03': set([(port, 0, 0) for port in range(20)]),
    'tc11-01': set([(port, 1, 4) for port in range(19)] + [(19, 0, 0)]),
    'tc11-02': set([(port, 1, 4) for port in range(19)] + [(19, 0, 0)]),
    'tc11-03': set([(port, 1, 4) for port in range(19)] + [(19, 0, 0)]),
    'tc12-01': set([(port, 1, queue) for port in range(32) for queue in range(5)]),
    'tc13-01': set([(port, 0, queue) for port in range(30) for queue in range(3)] + [(port, 1, queue) for port in range(30) for queue in range(5)])
}

expected_bandwidth = {
    'tc2-02': {(0, 1, 4): {'start': 1, 'stop': 1.6, 'bw': 50}},
    'tc2-03': {(0, 0, 0): {'start': 1, 'stop': 1.6, 'bw': 50}},
    'tc4-01': {(0, 0, 0): {'start': 1, 'stop': 2.0, 'bw': 100}},
    'tc4-02': {(port, 1, 4): {'start': 1, 'stop': 11, 'bw': 100} for port in range(4)},
    'tc4-03': {(port, 0, 0): {'start': 1, 'stop': 11, 'bw': 100} for port in range(4)},
    'tc4-04': {(port, 0, 0): {'start': 1, 'stop': 3.5, 'bw': 100} for port in range(3)},
    'tc6-01-01': {(0, 1, 4): {'start': 1, 'stop': 2.0, 'bw': 50}},
    'tc6-01-02': {(0, 1, 4): {'start': 1, 'stop': 2.0, 'bw': 50}},
    'tc6-01-03': {(0, 1, 4): {'start': 1, 'stop': 2.0, 'bw': 50}},
    'tc6-02-01': {(0, 0, 0): {'start': 1, 'stop': 1.5, 'bw': 100}},
    'tc6-02-02': {(0, 0, 0): {'start': 1, 'stop': 2.1, 'bw': 100}},
    'tc6-02-03': {(0, 0, 0): {'start': 1, 'stop': 3.0, 'bw': 100}},
    'tc8-01-01': {(0, 0, 0): {'start': 1, 'stop': 1.4, 'bw': 100}},
    'tc8-01-02': {(0, 0, 0): {'start': 1, 'stop': 2.1, 'bw': 100}},
    'tc8-02': {(port, 1, 4): {'start': 1, 'stop': 2.0, 'bw': 100} for port in range(5)},
    'tc8-07-01': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-02': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-03': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-04': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-05': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-06': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-07-07': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-08-01': {(port, 0, 1): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-08-02': {(port, 0, 1): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-08-03': {(port, 0, 1): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-08-04': {(port, 0, 1): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-09-01': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-09-02': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-09-03': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-09-04': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-10-01': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-10-02': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-10-03': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-10-04': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(2, 20)},
    'tc8-11-01': {(port, 0, 0): {'start': 1, 'stop': 1.5, 'bw': 100} for port in range(20)},
    'tc8-11-02': {(port, 0, 0): {'start': 1, 'stop': 1.5, 'bw': bw} for port, bw in enumerate([400] * 2 + [200] * 2 + [100] * 8)},
    'tc8-11-03': {(port, 1, 4): {'start': 1, 'stop': 1.5, 'bw': 100} for port in range(20)},
    'tc8-11-04': {tuple: {'start': 1, 'stop': 1.5, 'bw': 100} for tuple in congested_flows['tc8-11-04']},
    'tc8-12-01': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(20)},
    'tc8-12-02': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(20)},
    'tc8-12-03': {tuple: {'start': 1, 'stop': 1.1, 'bw': 100} for tuple in congested_flows['tc8-12-03']},
    'tc8-13-01': {(port, 0, 0): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(20)},
    'tc8-13-02': {(port, 1, 4): {'start': 1, 'stop': 1.1, 'bw': 100} for port in range(20)},
    'tc8-13-03': {tuple: {'start': 1, 'stop': 1.1, 'bw': 100} for tuple in congested_flows['tc8-13-03']},
    'tc10-01': {tuple: {'start': 1, 'stop': 1.4, 'bw': 100} for tuple in congested_flows['tc10-01']},
    'tc10-02': {tuple: {'start': 1, 'stop': 1.4, 'bw': 100} for tuple in congested_flows['tc10-02']},
    'tc10-03': {tuple: {'start': st, 'stop': 1.4, 'bw': 100} for st in np.arange(0.1, 0.5, 0.01) for tuple in congested_flows['tc10-02']},
    'tc11-01': {tuple: {'start': 1, 'stop': 1.4, 'bw': 100} for tuple in congested_flows['tc11-01']},
    'tc11-02': {tuple: {'start': 1, 'stop': 1.4, 'bw': 100} for tuple in congested_flows['tc11-02']},
    'tc11-03': {tuple: {'start': 1, 'stop': 1.4, 'bw': 100} for tuple in congested_flows['tc11-03']},
    'tc12-01': {(port, 1, queue): {'start': 1, 'stop': 1.05, 'bw': 250 * ratio / 7.0} for port in range(32) for queue, ratio in zip(range(5), [2, 2, 1, 1, 1])},
    'tc13-01': {(port, priority, queue): {'start': 1.001, 'stop': 2.0, 'bw': 12.5} for port in [30, 31] for priority in range(2) for queue in range(3 if priority == 0 else 5)}
}

def get_max_qlen(file, test_id, bm_alg):
    max_qlen = {}
    droped = np.zeros((nPort, nPrio, nQueue))
    withFlow = np.zeros((nPort, nPrio, nQueue))
    with open(file) as f:
        lines = f.readlines()

        for line in lines[1:]:
            line = line.split(',')
            if len(line) < 8:
                continue
            port = int(line[1])
            prio = int(line[3])
            queue = int(line[4])
            result = int(line[5])
            if withFlow[port][prio][queue] == 0 and result != 2:
                withFlow[port][prio][queue] = 1
            if result == 2 and droped[port][prio][queue] == 0:
                qlen = float(line[7][:-1])    # remove the \n at the end of line
                max_qlen[(port, prio, queue)] = qlen
                if test_id not in congested_flows or (port, prio, queue) not in congested_flows[test_id]:
                    print(file)
                    print("The drop line is: ")
                    print(line)
                    print("The drop queue is %d %d %d and the drop time is: %f" %(port,prio,queue,float(line[0])))
                droped[port][prio][queue] += 1
            elif result == 2:
                droped[port][prio][queue] += 1
        
        for port in range(nPort):
            for prio in range(nPrio):
                for queue in range(nQueue):
                    if droped[port][prio][queue] == 0 and withFlow[port][prio][queue] == 1:
                        print("The bm %s in testcase %s donot drop in %d %d %d" %(bm_alg, test_id, port, prio, queue))
    
    return max_qlen

def get_avg_throughput(test, bm_alg):
    avg_thput = {}
    file_pre = data_dir + bm_alg + qth_file_pre
    for port in range(nPort):
        for prio in range(nPrio):
            for queue in range(nQueue):
                filename = file_pre + test + "-p" + str(port) + "-pri" + str(prio) + "-q" + str(queue) + ".csv"
                if not os.path.isfile(filename):
                    continue

                with open(filename) as file:
                    lines = file.readlines()
                    if len(lines) <= 1:
                        continue

                    line1 = lines[1].split(',')
                    inter = float(line1[1]) - float(line1[0])

                    thput = []
                    tup = (port, prio, queue)
                    if test not in congested_flows or tup not in congested_flows[test]:
                        continue
                    flow_start = expected_bandwidth[test][tup]['start']
                    flow_stop = expected_bandwidth[test][tup]['stop']
                    for line in lines[1:]:
                        line = line.split(',')
                        if len(line) < 3:
                            continue
                        start = float(line[0])
                        end = float(line[1])
                        rate = float(line[2][:-1])/Gbps
                        if start >= flow_start and end <= flow_stop:
                            thput.append(rate)

                    if (len(thput) > 0):
                        thput = np.array(thput)
                        avg_thput[tup] = np.sum(thput) / ((flow_stop - flow_start) // inter)
                   
    return avg_thput
    

def score_burst_tests(test_id, bm_alg):
    bm_file = data_dir + bm_alg + bm_result_pre + test_id + '.csv'
    max_qlen = get_max_qlen(bm_file, test_id, bm_alg)
    baseline_file = data_dir + 'baseline' + bm_result_pre + test_id + '.csv'
    base_max_qlen = get_max_qlen(baseline_file, test_id, 'baseline')
    
    result = {}
    for key, value in max_qlen.items():
        if test_id not in congested_flows or key not in congested_flows[test_id]:
            if key not in base_max_qlen:
                result[key] = "base not drop but with bm drop" + str(value)
                continue
            result[key] = 10 * (value / base_max_qlen[key])

    return result        

def score_congested_tests(test, bm_alg):
    N = 0
    bw_sum = 0
    result = {}
    avg_thput = get_avg_throughput(test, bm_alg)
    for key, bw_a in avg_thput.items():
        if test in congested_flows and key in congested_flows[test]:
            N += 1
            bw_e = expected_bandwidth[test][key]['bw']
            bw_sum += (10 - min(abs(bw_a - bw_e) / bw_e, 10))
            
    if N > 0:
        result[key] = bw_sum / N       
    return result
            

def score_all_tests(bm_alg):
    scores = {}
    for i in range(2, tcscene + 1):
        for j in range(5, tccases + 1):
            test_id = 'tc' + str(i) + '-' + str(j).zfill(2)
            bm_file = data_dir + bm_alg + bm_result_pre + test_id + '.csv'
            if os.path.isfile(bm_file):
                print(test_id, "exits")
                # if test_id == "tc3-02":
                #     continue
                if test_id not in scores:
                    scores[test_id] = {'burst': {}, 'congested': {}}
                scores[test_id]['burst'] = score_burst_tests(test_id, bm_alg)    
                print(test_id, ": burst: ", scores[test_id]['burst'])
                scores[test_id]['congested'] = score_congested_tests(test_id, bm_alg)
                print(test_id, ": Congestion: ", scores[test_id]['congested'])
            
            for k in range(1, tcsubcs + 1):
                subtc_test_id = test_id + ("-" + str(k).zfill(2))
                bm_file = data_dir + bm_alg + bm_result_pre + subtc_test_id + ".csv"
                if os.path.isfile(bm_file):
                    print(subtc_test_id, "exits")
                    if subtc_test_id not in scores:
                        scores[subtc_test_id] = {'burst': {}, 'congested': {}}
                    scores[subtc_test_id]['burst'] = score_burst_tests(subtc_test_id, bm_alg)
                    print(subtc_test_id, ": burst: ", scores[subtc_test_id]['burst'])
                    scores[subtc_test_id]['congested'] = score_congested_tests(subtc_test_id, bm_alg)
                    print(subtc_test_id, ": Congestion: ", scores[subtc_test_id]['congested'])
    
    return scores

def main():
    for bm in comp_algs:
        scores = score_all_tests(bm)
        print(bm, ':')
        print(scores)
    
if __name__ == '__main__':
    main()
