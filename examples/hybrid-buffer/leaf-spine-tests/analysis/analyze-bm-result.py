#!/usr/bin/python3

# Analyse the burst obsorbing, maximum buffer usage
# and loss ratio from the bm-result file.


import os.path
import numpy as np

# prefix of the csv file
fpres = ["/home/slyang/hb-logs/output/bm-result-test-tc",
        "/home/slyang/hb-logs/output/bm-result-test2-tc"]

nport = 64
npriority = 4
nqueue = 8

tcscene = 15
tccases = 15
tcsubcs = 8

KB = 1024
MB = KB * 1024
GB = MB * 1024

def analyze(filename):
    droped = np.zeros((nport, npriority, nqueue))
    total = np.zeros((nport, npriority, nqueue))
    
    with open(filename) as file:
        lines = file.readlines()

        for line in lines[1:]:
            line = line.split(',')
            port = int(line[1])
            prio = int(line[3])
            queue = int(line[4])
            result = int(line[5])
            total[port][prio][queue] += 1
            if result == 2 and droped[port][prio][queue] == 0:
                burst = float(line[6])
                buffer = float(line[7][:-1])    # remove the \n at the end of line
                print("\tport: ", port, ", prio: ", prio, ", queue: ", queue)
                print("\t\tburst obsorbing: ", round(burst/GB, 2), "GB(", round(burst/MB, 2), "MB)")
                print("\t\tmaximum buffer usage: ", round(buffer/GB, 2), "GB(", round(burst/MB, 2), "MB)")
                droped[port][prio][queue] += 1
            elif result == 2:
                droped[port][prio][queue] += 1

    for p in range(nport):
        for pr in range(npriority):
            for q in range(nqueue):
                if total[p][pr][q] > 0:
                    lrate = droped[p][pr][q] / total[p][pr][q]
                    print("\tport: ", p, ", prio: ", pr, ", queue: ", q)
                    print("\t\tloss ratio: ", round(lrate*100, 2), "%")

for fpre in fpres:    
    for i in range(1, tcscene + 1):
        for j in range(1, tccases + 1):    
            filename = fpre + str(i) + "-" + str(j).zfill(2) + ".csv"
            if os.path.isfile(filename):
                print(fpre + str(i) + "-" + str(j).zfill(2) + ":")
                analyze(filename)
            
            for k in range(1, tcsubcs + 1):
                filename = fpre + str(i) + "-" + str(j).zfill(2) + "-" + str(k).zfill(2) + ".csv"
                if os.path.isfile(filename):
                    print("test2-tc" + str(i) + "-" + str(j).zfill(2) + "-" + str(k).zfill(2) + ":")
                    analyze(filename)
