#!/usr/bin/python3

import os.path
import numpy as np
import subprocess
import threading
import queue
import time
import copy
import math

testcase_Pre = 'hybrid-buffer-test3'

testdata_Pre = '/home/slyang/tmp-log/final/'
cwd = '--cwd=' + testdata_Pre

freqNDivision = 10
pfcNDivision = 30

# The max Mtu size that the ns3 can afford is 65535.
maxNs3Pktsize = 65535
pktSize = [64, 512, 1500, 4500, 10500, 15000, 30000, 60000]
burstNum = [1, 25, 50, 75, 100]
pauPort = [0, 2, 4]
normall_fullmeshcase = ['tc7-09', 'tc7-10', 'tc8-03', 'tc8-07', 'tc8-08', 'tc8-09', 'tc8-10', 'tc8-21', 'tc8-23', 'tc8-19-0', 'tc8-19-2', 'tc8-19-4']
offchipfreq_fullmeshcase = ['tc7-07']
PFCPause_fullmeshcase = ['tc8-24']

overleafNDivision = 10
overleafMaxPktsize = 30000
overleafTestcase = ['tc8-22', 'tc7-05']

congested_flows = {
    'tc8-07': set([(port, 0, 0) for port in range(0, 18)]),
    'tc8-08': set([(port, 1, 0) for port in range(0, 18)]),
    'tc8-09': set([(port, 0, 0) for port in range(0, 18)]),
    'tc8-10': set([(port, 1, 0) for port in range(0, 18)]),
    'tc8-21': set([(port, 0, 0) for port in range(0, 10)]),
    'tc8-23': set([(port, 0, 0) for port in range(12, 15)]),
    'tc8-19-0': set([(port, 0, 0) for port in range(1, 12)]),
    'tc8-19-2': set([(port, 0, 0) for port in range(0, 2)] + [(port, 0, 0) for port in range(3, 12)]),
    'tc8-19-4': set([(port, 0, 0) for port in range(0, 4)] + [(port, 0, 0) for port in range(5, 12)])
}

# empty now to fill up later.
# key is the testid and the result to be size and burstNum
FullmeshResult = {
    "sample": (0, 0),
}

# empty now to fill up later.
# key is the testid, size and burstNum and the result to beoffchipFreq
FreqResult = {
    ("sample", 0, 0): 100
}

# empty now for later to fill up.
# key is the testcase
# and the result to be the drop port id list.
PFCPauseResult = {
    "sample": []
}

# empty now for later to fill up.
# key is the testcase
# and the result to be the drop pktsize
OverleafResults = {
    "sample": 100
}

# find the biggest pktSize to accelerte ns-3 simulation.
def find_largest_factor_below_limit(number, limit):
    largest_factor = 1
    for factor in range(2, min(number // 2, limit) + 1):
        if number % factor == 0:
            largest_factor = factor
    return largest_factor

def analysis_Drop(test_id, testcase):
    print("Begin to analysis %s" %(testcase))
    filename = 'bm-result-test3-' + testcase
    file = testdata_Pre + filename + ".csv"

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
            ## and not congested
            if result == 2:
                if test_id in PFCPause_fullmeshcase:
                    # in testcase the port just drop.
                    if port not in PFCPauseResult[testcase]:
                        PFCPauseResult[testcase].append(port)
                elif (test_id not in congested_flows or (port, prio, queue) not in congested_flows[test_id]):
                    print(testcase)
                    print(line)
                    print("drop!")
                    return True
    print(testcase)
    print("Do not drop at all.")
    return False


# What we want to implement in this script is: 
# To help us to test all the fullmesh case automically.
def run_local_program(arg, test_id, testcase, q):
    # run ns3 testcase with arg
    print(cwd)
    print(arg)
    print(testcase)
    process = subprocess.Popen(['../../../ns3', 'run', cwd, arg], stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    # wait for process finish and get output
    stdout, stderr = process.communicate()

    # get the return code
    return_code = process.wait()
    
    print("%s done!" %(testcase))

    # some finish return.
    if return_code == 0:
        print("Command executed successfully %s." %(testcase))
        if analysis_Drop(test_id, testcase):
            q.put(True)
            return
        q.put(False)
        return
    else:
        print("Command failed with return code:", return_code)
        print("Error Output:")
        print(stderr.decode())
        exit

# The normal testcase with only fullmesh.
def test_normal_fullmeshcase(test_id):
    # for normal fullmesh, we need to find out
    print("Running test case %s"% (test_id))
    threads = []
    # First we need to find out the whole scope of droping
    results = []
    for size in pktSize:
        arg = "\"" + testcase_Pre + "-" + test_id + " --FlowSize=" + str(size) + " --BurstNum=" + str(100) +  "\""
        testcase = test_id + "-" + str(size) + str(100)
        q = queue.Queue()
        results.append(q)
        t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
        threads.append(t)

    # start
    for t in threads:
        t.start()
        time.sleep(1)

    # wait
    for t in threads:
        t.join()

    # find the scope of pktsize
    if results[-1].get() != True:
        print("Error Output: Something wrong while using max pktsize and burstnum but no drop %s", test_id)
        FullmeshResult[test_id] = (-1, -1)
        return
    
    # find the smallest pktsize that has dropped a pkt.
    size = pktSize[0]
    for index, result in enumerate(results):
        print("The index is %d" %(index))
        if result.get() == True:
            size = pktSize[index]
            break

    print("Testcase %s find the pktSize to be %d" %(test_id, size))
    # instead of shallow copy here, we do need to create a new list here.
    burstNumLocal = copy.deepcopy(burstNum)

    while True:
        threads.clear()
        results.clear()
        # specify the burst num.
        for burst in burstNumLocal:
            arg = "\"" + testcase_Pre + "-" + test_id + " --FlowSize=" + str(size) + " --BurstNum=" + str(burst) + "\""
            testcase = test_id + "-" + str(size) + str(burst)
            q = queue.Queue()
            results.append(q)
            t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
            threads.append(t)

        # start
        for t in threads:
            t.start()
            time.sleep(1)

        # wait
        for t in threads:
            t.join()   

        burstLow = burstNumLocal[0]
        burstHigh = burstNumLocal[-1]
        for index, result in enumerate(results):
            print("The index is %d" %(index))
            if result.get() == False:
                burstLow = burstNumLocal[index]
                print("burstLow %d " %(burstLow))
            else:
                burstHigh = burstNumLocal[index]
                print("burstHigh %d " %(burstHigh))
                break

        print("burstLow %s burstHigh %s" %(burstLow, burstHigh))

        if burstHigh - burstLow <= 5:
            if size <= pktSize[0]:
                FullmeshResult[test_id] = (size, burstLow)
                print("Testcase %s drop with pktsize %d and burstNum %d"%(test_id, size, burstLow))
                break
            else:
                size = int(size / 5)
                burstLow = burstLow * 5
                burstHigh = burstHigh * 5

        burstNumLocal.clear()
        burstStep = int((burstHigh - burstLow) / 4)
        for i in range(5):
            burstNumLocal.append(burstStep * i + burstLow)
        
        if burstNumLocal[-1] < burstHigh:
            burstNumLocal.append(burstHigh)

def test_freq_fullmesh(size, burstnum, test_id):
    burstNumLocal = []
    results = []
    burstnum = burstnum
    burstStep = burstnum / freqNDivision
    for i in range(freqNDivision):
        burst = int(burstnum - burstStep * i)
        if burst > 0:
            burstNumLocal.append(burst)
    
    threads = []
    key = []
    for burst in burstNumLocal:
        for i in range(11):
            freq = i * 10
            totalSize = size * burst
            size1 = find_largest_factor_below_limit(totalSize, maxNs3Pktsize)
            burst1 = int(totalSize / size1)
            arg = "\"" + testcase_Pre + "-" + test_id + " --FlowSize=" + str(size1) + " --BurstNum=" + str(burst1) + " --OffChipFrequency=" + str(freq) + "\""
            testcase = test_id + "-" + str(size1) + str(burst1) + str(i)
            key.append(((test_id, size, burst), freq))
            FreqResult[key[-1][0]] = 100
            q = queue.Queue()
            results.append(q)
            t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
            threads.append(t)
            
    # start
    for t in threads:
        t.start()
        time.sleep(1)

    # wait
    for t in threads:
        t.join()
    
    for index, result in enumerate(results):
        # Find the smallest not Drop a packet.
        # Just find first 
        if result.get() == False and FreqResult[key[index][0]] > key[index][1]:
            FreqResult[key[index][0]] = key[index][1]

def test_pfc_fullmesh(size, burstnum, test_id):
    burstNumLocal = []
    results = []
    burstStep = burstnum / pfcNDivision
    for i in range(pfcNDivision):
        burst = int(burstnum - burstStep * i)
        if burst > 0:
            burstNumLocal.append(burst)
    
    threads = []
    for burst in burstNumLocal:
        totalSize = size * burst
        size1 = find_largest_factor_below_limit(totalSize, maxNs3Pktsize)
        burst1 = int(totalSize / size1)
        arg = "\"" + testcase_Pre + "-" + test_id + " --FlowSize=" + str(size1) + " --BurstNum=" + str(burst1) + "\""
        testcase = test_id + "-" + str(size1) + str(burst1)
        PFCPauseResult[testcase] = []
        q = queue.Queue()
        results.append(q)
        t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
        threads.append(t)
    
    # start
    for t in threads:
        t.start()
        time.sleep(1)

    # wait
    for t in threads:
        t.join()

def test_overleaf_testcase(test_id):
    pktsizeList = []
    overleafStep = overleafMaxPktsize / overleafNDivision
    for i in range(overleafNDivision+1):
        pktsize = int(i * overleafStep)
        if pktsize != 0:
            pktsizeList.append(pktsize)
    
    threads = []
    results = []
    for size in pktsizeList:
        arg = "\"" + testcase_Pre + "-" + test_id + " --PktSize=" + str(size) + "\""
        testcase = test_id + "-" + str(size)
        q = queue.Queue()
        results.append(q)
        t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
        threads.append(t)
    
    # start
    for t in threads:
        t.start()
        time.sleep(1)

    # wait
    for t in threads:
        t.join()
    
    while True:
        pktsizeLow = pktsizeList[0]
        pktsizeHigh = pktsizeList[-1]
        for index, result in enumerate(results):
            if result.get() == False:
                pktsizeLow = pktsizeList[index]
                print("pktsizeLow %d " %(pktsizeLow))
            else:
                pktsizeHigh = pktsizeList[index]
                break

        print("pktsizeLow %s pktsizeHigh %s" %(pktsizeLow, pktsizeHigh))

        if pktsizeHigh - pktsizeLow <= 500:
            OverleafResults[test_id] = pktsizeLow
            print("Testcase %s drop with pktsize %d"%(test_id, pktsizeLow))
            break

        step = int((pktsizeHigh - pktsizeLow) / overleafNDivision)
        pktsizeList.clear()
        threads.clear()
        results.clear()
        for i in range(overleafNDivision):
            size = pktsizeLow + i * step
            pktsizeList.append(size)

        for size in pktsizeList:
            arg = "\"" + testcase_Pre + "-" + test_id + " --PktSize=" + str(size) + "\""
            testcase = test_id + "-" + str(size)
            q = queue.Queue()
            results.append(q)
            t = threading.Thread(target=run_local_program, args=(arg, test_id, testcase, q))
            threads.append(t)
        
        # start
        for t in threads:
            t.start()
            time.sleep(1)

        # wait
        for t in threads:
            t.join()

def run_normal_tasks():
    tasks = []
    for testcase in normall_fullmeshcase:
        t = threading.Thread(target=test_normal_fullmeshcase, args=(testcase,))
        tasks.append(t)
    
    # start
    for t in tasks:
        t.start()

    # wait
    for t in tasks:
        t.join()

    print("--- normal fullmesh result ...")
    print(FullmeshResult)

def run_pfc_and_offchip_testcase():
    tasks = []
    tasks.clear()
    # all the freq testcase is based on 8-03.
    size, burstnum = FullmeshResult['tc8-03']
    for freqTestcase in offchipfreq_fullmeshcase:
        t = threading.Thread(target=test_freq_fullmesh, args=(size, burstnum, freqTestcase,))
        tasks.append(t)

    # start
    for t in tasks:
        t.start()

    # wait
    for t in tasks:
        t.join()
    
    print("\n\n--- freq fullmesh result ...")
    print(FreqResult)

    # last we test PFC Fullmesh.
    tasks.clear()
    # all the PFC testcase is also based on 8-03.
    for pfcTestcase in PFCPause_fullmeshcase:
        t = threading.Thread(target=test_pfc_fullmesh, args=(size, burstnum, pfcTestcase,))
        tasks.append(t)

    # start
    for t in tasks:
        t.start()

    # wait
    for t in tasks:
        t.join()

    print("\n\n--- Pfc fullmesh result ...")
    print(PFCPauseResult)

def run_overleafcopy_testcase():
    tasks = []
    for testcase in overleafTestcase:
        t = threading.Thread(target=test_overleaf_testcase, args=(testcase,))
        tasks.append(t)
    
    # start
    for t in tasks:
        t.start()

    # wait
    for t in tasks:
        t.join()

    print("--- overleaf result ...")
    print(OverleafResults)
    
def show_result():
    print("--- normal fullmesh result ...")
    print(FullmeshResult)
    print("\n\n--- freq fullmesh result ...")
    print(FreqResult)
    print("\n\n--- Pfc fullmesh result ...")
    print(PFCPauseResult)
    print("--- overleaf result ...")
    print(OverleafResults)

def wait_all_tasks():
    run_normal_tasks()
    run_pfc_and_offchip_testcase()
    run_overleafcopy_testcase()
    show_result()

def main():
    wait_all_tasks()
    
if __name__ == '__main__':
    main()
