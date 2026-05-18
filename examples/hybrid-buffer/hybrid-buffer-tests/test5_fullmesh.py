#!/usr/bin/python3

# python script used to parallel accelerate hybrid-buffer test.
# Author: Shunlei Yang 

import os.path
import numpy as np
import subprocess
import threading
import queue
import time
import copy

#########################################################
### Some Path Set.
# Use to redirect to your own test with test file pre.
testcase_Pre = 'hybrid-buffer-test5'

# use to locate your own test trace data file path.
testdata_Pre = '/home/slyang/tmp-log/test/'
cwd = '--cwd=' + testdata_Pre
exit_on_drop = ' --ExitOnDrop=true'
#########################################################

#########################################################
### Some Testcase Set.
# The max Mtu size that the ns3 can afford is 60000.
maxMtu = 60000
# The N division set.
NDivision = 10

# Minimum packet searching granularity
minPktSizeGranu = 100

### The testcase name pattern is as followed:
### test5-tcx-xx-[xx]-(调度策略be/cs7/8cos)-bm[-9600-1]
packetFilter = ['8cos', 'be', 'cs7']
bufferManagement = ['HW']

# The normal fullmesh need to find out the pktsize only
# within range 9600
pktsize9600_fullmeshcase = {
    'tc7-05': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc7-09': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc8-01': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc8-02': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc8-03': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc8-18': set([('8cos', bm) for bm in bufferManagement]),
    'tc8-21': set([('8cos', bm) for bm in bufferManagement]),
}

# The fullmesh testcase that need to change offchip freq.
# search range 9600
offchipFreq = [90, 80]
offchipfreq_fullmeshcase = {
    'tc7-07': set([(freq, '8cos', bm) for freq in offchipFreq for bm in bufferManagement])
}

# The fullmesh testcase that need to change
# search range 9600
pausePort = [0, 2, 4]
PFCPause_fullmeshcase = {
    'tc8-19': set([(pause, pf, bm) for pause in pausePort for pf in packetFilter for bm in bufferManagement])
}

# The fullmesh test case with huge queues.
# search range 9600
pktsize9600_sq_fullmeshcase = {
    'tc7-10': set([(pf, bm) for pf in packetFilter for bm in bufferManagement]),
    'tc8-23': set([(pf, bm) for pf in packetFilter for bm in bufferManagement])
}

# The normal fullmesh need to find out the biggest burst.
burstPktSize = [64, 512, 1500, 4500, 10500, 15000, 30000, 60000]
burst_fullmeshcase = {
    'tc8-07': set([('cs7', bm) for bm in bufferManagement]),
    'tc8-08': set([('be', bm) for bm in bufferManagement]),
    'tc8-09': set([('be', bm) for bm in bufferManagement]),
    'tc8-10': set([('cs7', bm) for bm in bufferManagement])
}
#########################################################

#########################################################
### Result.
# empty now to fill up later.
# key is the testid and the result to be size and burstNum
FullmeshResult = {
    "sample": (0, 0),
}
######################################################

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
        print("Testcase %s no drop !!!." %(testcase))
        q.put(False)
    else:
        print("Testcase %s dropped !!!." %(testcase))
        q.put(True)
        print(stdout.decode())
        print(stderr.decode())

# find the biggest pktSize to accelerte ns-3 simulation.
def find_largest_factor_below_limit(number, limit):
    largest_factor = 1
    for factor in range(2, min(number // 2, limit) + 1):
        if number % factor == 0:
            largest_factor = factor
    return largest_factor

def get_biggest_size_and_burst(size, burst):
    totalSize = size * burst
    if totalSize < maxMtu:
        return (totalSize, 1)

    biggestSize = find_largest_factor_below_limit(totalSize, maxMtu)
    newBurst = int(totalSize / biggestSize)
    
    return (biggestSize, newBurst)

# The normal testcase with only fullmesh.
def ndivision_test(test_id, test_arg, maxsize):
    # for normal fullmesh, we need to find out
    print("Running test case %s"% (test_id))
    threads = []
    # First we need to find out the whole scope of droping
    results = []
    pktSize = []
    
    burstNum = [1]
    for i in range(NDivision):
        burstNum.append((i + 1) * 10)
    
    if maxsize > maxMtu:
        assert("The size should not be bigger than mtu")

    ## the search size.
    if maxsize == 0:
        # Burst find, we need to use the big range to accelerate
        # the whole 
        pktSize = burstPktSize
    else:
        size = int(maxsize / 100)

    # for burst, first we need to find the Approximate range.
    if maxsize == 0:
        for size in pktSize:
            (pkt, pktNum) = get_biggest_size_and_burst(size, 100)
            if pkt <= 30:
                assert("flow size should be larger than 30")
            arg = "\"" + testcase_Pre + "-" + test_arg + " --FlowSize=" + str(pkt) + " --BurstNum=" + str(pktNum) + exit_on_drop + "\""
            testcase = test_id + "-" + str(pkt) + '-' + str(pktNum)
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
            (pkt, pktNum) = get_biggest_size_and_burst(size, burst)
            if pkt <= 30:
                assert("flow size should be larger than 30")
            arg = "\"" + testcase_Pre + "-" + test_arg + " --FlowSize=" + str(pkt) + " --BurstNum=" + str(pktNum) + exit_on_drop + "\""
            testcase = test_id + "-" + str(pkt) + "-" + str(pktNum)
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
        if burstHigh == burstNumLocal[0]:
            print("Error, testcase %s dropped even with lowest size (%d, %d)"%(test_id, size, burstHigh))
            FullmeshResult[test_id] = (-1, -1)
            break

        if burstHigh - burstLow <= 3:
            # less than the mini 
            if size <= minPktSizeGranu:
                FullmeshResult[test_id] = (size, burstLow)
                print("Testcase %s no drop with pktsize %d and burstNum %d, burstHigh=%d"%(test_id, size, burstLow, burstHigh))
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

def generate_testcasename(test_id, pf, bm, subtest=None, subArg=""):
    filearg = test_id + " --pf=" + pf + " --bm=" + bm + subArg
    if subtest != None:
        test_id = test_id + '-' + str(subtest)
    filename = test_id + '-' + pf + '-' + bm
    return (filename, filearg)

def run_tasks():
    tasks = []
    ## 9600
    for test_id in pktsize9600_fullmeshcase:
        for testarg in pktsize9600_fullmeshcase[test_id]:
            testcase, testarg = generate_testcasename(test_id, testarg[0], testarg[1])
            t = threading.Thread(target=ndivision_test, args=(testcase, testarg, 9600,))
            tasks.append(t)

    ## burst
    for test_id in burst_fullmeshcase:
        for testarg in burst_fullmeshcase[test_id]:
            testcase, testarg = generate_testcasename(test_id, testarg[0], testarg[1])
            t = threading.Thread(target=ndivision_test, args=(testcase, testarg, 0,))
            tasks.append(t)

    ## offchipFreq
    for test_id in offchipfreq_fullmeshcase:
        for testarg in offchipfreq_fullmeshcase[test_id]:
            arg = " --OffChipFrequency=" + str(testarg[0])
            testcase, testarg = generate_testcasename(test_id, testarg[1], testarg[2], testarg[0], arg)
            t = threading.Thread(target=ndivision_test, args=(testcase, testarg, 9600,))
            tasks.append(t)

    ## pause
    for test_id in PFCPause_fullmeshcase:
        for testarg in PFCPause_fullmeshcase[test_id]:
            arg = " --OnPort=" + str(testarg[0])
            testcase, testarg = generate_testcasename(test_id, testarg[1], testarg[2], testarg[0], arg)
            t = threading.Thread(target=ndivision_test, args=(testcase, testarg, 9600,))
            tasks.append(t)

    # start
    for t in tasks:
        t.start()
        time.sleep(1)        

    # wait
    for t in tasks:
        t.join()

    print("--- normal fullmesh result ...")
    print(FullmeshResult)

def show_result():
    print("--- normal fullmesh result ...")
    print(FullmeshResult)

def wait_all_tasks():
    run_tasks()
    show_result()

def main():
    wait_all_tasks()
    
if __name__ == '__main__':
    main()
