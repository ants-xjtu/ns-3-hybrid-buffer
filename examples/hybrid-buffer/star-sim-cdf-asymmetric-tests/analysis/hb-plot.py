import sys
sys.path.append("../../../../utils/plot")

import os
import plot as myplot
import pandas as pd
myplot.plt.rcParams.update({'figure.max_open_warning': 0})

data_dir =f'/home/slyang/tmp-log/HW/'

savepath = f'/home/slyang/tmp-log/HW/fig'

nPort = 64
nPrio = 2
nQueue = 5

interval = 100
KB = 1024
MB = KB*1024
GB = MB*1024
Gbps = 1000*1000*1000
ns = 1000*1000*1000

### Buffer Usage Part.
def buffer_usage_plot(filename, id):
    # Buffer usage (SRAM/Wcache/DRAM)
    with open(filename) as file:
        next(file)

        time = []
        sram = []
        wcache = []
        dram = []
        lineNum = 0
        for line in file:
            lineNum += 1
            if lineNum % interval == 0 or lineNum // interval < 2:
                line = line.split(',')
                if len(line) < 4:
                    continue
                time.append(float(line[0]))
                sram.append(float(line[1])/MB)
                wcache.append(float(line[2])/KB)
                dram.append(float(line[3][:-1])/GB)    # remove \n at the end of line

        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Buffer Usage(MB)')
        lp.plot(time, sram, label='SRAM')
        png = 'buffer-usage-' + id + '-SRAM' + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Buffer Usage(KB)')
        lp.plot(time, wcache, label='Wcache')
        png = 'buffer-usage-' + id + '-Wcache' + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Buffer Usage(GB)')
        lp.plot(time, dram, label='DRAM')
        png = 'buffer-usage-' + id + '-DRAM' + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_wcache_usage_plot(file_pre, id):
    # Port/Queue throughput
    wcache_usage = {}
    filename = file_pre + ".csv"
    if not os.path.isfile(filename):
        return

    with open(filename) as file:
        lines = file.readlines()
        if len(lines) <= 1:
            return

        lineNum = 0
        inter = interval
        queueNum = 0

        for line in lines[1:]:
            lineNum += 1
            if lineNum % inter == 0 or lineNum // interval < 2:
                line = line.split(',')
                if len(line) < 5:
                    continue
                time0 = (float(line[0]))
                wcache0 = (float(line[4])/KB)
                port = line[1]
                prio = line[2]
                queue = line[3]

                if (port, prio, queue) not in wcache_usage.keys():
                    time = []
                    wcache = []
                    wcache_usage[(port, prio, queue)] = (time, wcache)
                    queueNum += 1
                    inter = round(interval / queueNum)
                else:
                    wcache_usage[(port, prio, queue)][0].append(time0)
                    wcache_usage[(port, prio, queue)][1].append(wcache0)

    if len(wcache_usage) == 0:
        return
    for key in wcache_usage.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('WCache_Usage(KB)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)

        lp.plot(wcache_usage[key][0], wcache_usage[key][1], label=label)

        png = 'queue-wcache-usage-' + id + label +  '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_sram_usage_plot(file_pre, id):
    # Port/Queue throughput
    sram_usage = {}
    filename = file_pre + ".csv"
    if not os.path.isfile(filename):
        return

    with open(filename) as file:
        lines = file.readlines()
        if len(lines) <= 1:
            return

        lineNum = 0
        inter = interval
        queueNum = 0

        for line in lines[1:]:
            lineNum += 1
            if lineNum % inter == 0 or lineNum // interval < 2:
                if len(line) < 5:
                    continue
                line = line.split(',')
                time0 = (float(line[0]))
                sram0 = (float(line[4])/MB)
                port = line[1]
                prio = line[2]
                queue = line[3]

                if (port, prio, queue) not in sram_usage.keys():
                    time = []
                    sram = []
                    sram_usage[(port, prio, queue)] = (time, sram)
                    queueNum += 1
                    inter = round(interval / queueNum)
                else:
                    sram_usage[(port, prio, queue)][0].append(time0)
                    sram_usage[(port, prio, queue)][1].append(sram0)
                        
    if len(sram_usage) == 0:
        return

    for key in sram_usage.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Sram_Usage(MB)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)
        lp.plot(sram_usage[key][0], sram_usage[key][1], label=label)

        png = 'queue-sram-usage-' + id + label + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_hbm_usage_plot(file_pre, id):
    # Port/Queue throughput
    hbm_usage = {}
    filename = file_pre + ".csv"
    if not os.path.isfile(filename):
        return

    with open(filename) as file:
        lines = file.readlines()
        if len(lines) <= 1:
            return

        lineNum = 0
        inter = interval
        queueNum = 0

        for line in lines[1:]:
            lineNum += 1
            if lineNum % inter == 0 or lineNum // interval < 2:
                line = line.split(',')
                if len(line) < 5:
                    continue
                time0 = (float(line[0]))
                hbm0 = (float(line[4])/GB)
                port = line[1]
                prio = line[2]
                queue = line[3]

                if (port, prio, queue) not in hbm_usage.keys():
                    time = []
                    hbm = []
                    hbm_usage[(port, prio, queue)] = (time, hbm)
                    queueNum += 1
                    inter = round(interval / queueNum)
                else:
                    hbm_usage[(port, prio, queue)][0].append(time0)
                    hbm_usage[(port, prio, queue)][1].append(hbm0)


    if len(hbm_usage) == 0:
        return

    for key in hbm_usage.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Hbm_Usage(GB)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)
        lp.plot(hbm_usage[key][0], hbm_usage[key][1], label=label)

        png = 'queue-hbm-usage-' + id + label + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()


### Throughput Part
def hbm_throughput_plot(throughput_filename, rowbuffer_filename, id):
    # HBM throughput
    df = pd.read_csv(rowbuffer_filename)

    df_latency = df[df['controller_id'] != 'controller7']
    grouped_latency = df_latency.groupby('time').sum().reset_index()
    grouped_latency['row_buffer_read_miss_rate'] = grouped_latency['row_buffer_read_miss'] / grouped_latency['row_buffer_read_access']
    grouped_latency['row_buffer_write_miss_rate'] = grouped_latency['row_buffer_write_miss'] / grouped_latency['row_buffer_write access']
    
    df_throughput = pd.read_csv(throughput_filename)
    
    rowbuffer_time = grouped_latency['time'].tolist()
    read_miss_rate = grouped_latency['row_buffer_read_miss_rate'].tolist()
    write_miss_rate = grouped_latency['row_buffer_write_miss_rate'].tolist()
    
    # 提取读写速率数据
    throughput_time = df_throughput['start'].tolist()
    read_rate = df_throughput['read_rate'] / Gbps  # 转换为Gbps
    write_rate = df_throughput['write_rate'] / Gbps  # 转换为Gbps
    overall_rate = read_rate + write_rate
    
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('Time(s)')
    myplot.plt.ylabel('Throughput(Gbps)')
    lp.plot(throughput_time, read_rate, label='Read')
    lp.plot(throughput_time, write_rate, label='Write')
    png = 'hbm-throughput-' + id + '.png'
    myplot.plt.savefig(os.path.join(savepath, png))
    myplot.plt.clf()
    
    fig, ax1 = myplot.plt.subplots(figsize=(14, 8))
    
    color = 'tab:blue'
    ax1.set_xlabel('Time (s)')
    ax1.set_ylabel('Throughput (Gbps)', color=color)
    ax1.plot(throughput_time, overall_rate, label='Overall Throughput', color='red', linestyle='-')
    ax1.tick_params(axis='y', labelcolor=color)
    ax1.legend(loc='lower left')
    
    ax2 = ax1.twinx()
    color = 'tab:orange'
    ax2.set_ylabel('Miss Rate', color=color)
    ax2.plot(rowbuffer_time, read_miss_rate, label='Read Row Buffer Miss Rate', color='orange', linestyle='--')
    ax2.plot(rowbuffer_time, write_miss_rate, label='Write Row Buffer Miss Rate', color='purple', linestyle='--')
    ax2.tick_params(axis='y', labelcolor=color)
    ax2.legend(loc='lower right')

    myplot.plt.title('HBM Throughput and Row Buffer Miss Rates Over Time')
    fig.tight_layout()
    
    png = f'rowbuffer-{id}.png'
    myplot.plt.savefig(os.path.join(savepath, png))
    myplot.plt.clf()

def wcache_throughput_plot(filename, id):
    # HBM throughput
    with open(filename) as file:
        lines = file.readlines()

        if len(lines) <= 1:
            return

        time = []
        read = []
        write = []
        line1 = lines[1].split(',')
        start = float(line1[0])
        inter = float(line1[1]) - start
        time.append(start)
        read.append(0)
        write.append(0)
        for line in lines[1:]:
            line = line.split(',')
            if len(line) < 5:
                continue
            try:
                cur = float(line[1])
            except ValueError:
                continue
            else :
                time.append(cur)
                read.append(float(line[2])/Gbps)
                write.append(float(line[3][:-1])/Gbps)

        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        lp.plot(time, read, label='Read')
        lp.plot(time, write, label='Write')
        png = 'wcache-throughput-' + id + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def sram_throughput_plot(filename, id):
    # HBM throughput
    with open(filename) as file:
        lines = file.readlines()
        
        if len(lines) <= 1:
            return

        time = []
        read = []
        write = []
        line1 = lines[1].split(',')
        start = float(line1[0])
        inter = float(line1[1]) - start
        time.append(start)
        read.append(0)
        write.append(0)
        for line in lines[1:]:
            if len(line) < 4:
                continue
            line = line.split(',')
            cur = float(line[1])
            time.append(cur)
            read.append(float(line[2])/Gbps)
            write.append(float(line[3][:-1])/Gbps)

        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        lp.plot(time, read, label='Read')
        lp.plot(time, write, label='Write')
        png = 'sram-throughput-' + id + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf() 
        
def queue_throughput_plot(file_pre, id):
    # Port/Queue throughput
    thput = {}
    for port in range(nPort):
        for prio in range(nPrio):
            for queue in range(nQueue):
                filename = file_pre + "-p" + str(port) + "-pri" + str(prio) + "-q" + str(queue) + ".csv"
                if not os.path.isfile(filename):
                    continue

                with open(filename) as file:
                    lines = file.readlines()
                    if len(lines) <= 1:
                        continue

                    line1 = lines[1].split(',')
                    line_1 = lines[-1].split(',')
                    start0 = round(float(line1[0])*ns)
                    end0 = round(float(line_1[1])*ns)
                    inter = round(float(line1[1])*ns - start0)
                    time = [t/ns for t in range(start0, end0+inter, inter)]

                    for line in lines[1:]:
                        line = line.split(',')
                        if len(line) < 3:
                            continue
                        start = float(line[0])*ns
                        end = float(line[1])*ns
                        rate = float(line[2][:-1])/Gbps
                        if (port, prio, queue) not in thput.keys():
                            time_t = []
                            thput_t = [0]*len(time)
                            thput[(port, prio, queue)] = (time, thput_t)
                        else:
                            thput[(port, prio, queue)][1][round((int(end)-start0)/inter)] = rate
    
    if len(thput) == 0:
        return
    for key in thput.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)
        lp.plot(thput[key][0], thput[key][1], label=label)

        png = 'queue-throughput-' + id + label + '.png'
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_read_write_throughput_plot(read_file_pre, write_file_pre, id, name):
    read_thput = {}
    write_thput = {}
    for port in range(nPort):
        read_filename = read_file_pre + "-p" + str(port) + ".csv"
        write_filename = write_file_pre + "-p" + str(port) + ".csv"
        if not os.path.isfile(read_filename) or not os.path.isfile(write_filename):
            continue

        with open(read_filename) as file:
            lines = file.readlines()
            if len(lines) <= 1:
                continue

            line1 = lines[1].split(',')
            line_1 = lines[-1].split(',')
            start0 = round(float(line1[0])*ns)
            end0 = round(float(line_1[1])*ns)
            inter = round(float(line1[1])*ns - start0)
            time = [t/ns for t in range(start0, end0+inter, inter)]

            for line in lines[1:]:
                line = line.split(',')
                if len(line) < 5:
                    continue
                start = float(line[0])*ns
                end = float(line[1])*ns
                prio = line[2]
                queue = line[3]
                read_rate = float(line[4])/Gbps

                if (port, prio, queue) not in read_thput.keys():
                    time_t = []
                    thput_t = [0]*len(time)
                    read_thput[(port, prio, queue)] = (time, thput_t)
                else:
                    read_thput[(port, prio, queue)][1][round((int(end)-start0)/inter)] = read_rate

        with open(write_filename) as file:
            lines = file.readlines()
            if len(lines) <= 1:
                continue

            line1 = lines[1].split(',')
            line_1 = lines[-1].split(',')
            start0 = round(float(line1[0])*ns)
            end0 = round(float(line_1[1])*ns)
            inter = round(float(line1[1])*ns - start0)
            time = [t/ns for t in range(start0, end0+inter, inter)]

            for line in lines[1:]:
                line = line.split(',')
                if len(line) < 5:
                    continue
                start = float(line[0])*ns
                end = float(line[1])*ns
                prio = line[2]
                queue = line[3]
                write_rate = float(line[4])/Gbps

                if (port, prio, queue) not in write_thput.keys():
                    time_t = []
                    thput_t = [0]*len(time)
                    write_thput[(port, prio, queue)] = (time, thput_t)
                else:
                    write_thput[(port, prio, queue)][1][round((int(end)-start0)/inter)] = write_rate

    # read_throughput_plot
    if len(read_thput) == 0:
        return

    for key in read_thput.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)
        lp.plot(read_thput[key][0], read_thput[key][1], label=label + "read")
        lp.plot(write_thput[key][0], write_thput[key][1], label=label + "write")

        png = name + id + label + '.png'
        png = png.removeprefix(data_dir + '/')
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_read_throughput_plot(file_pre, id):
    # Port/Queue throughput
    read_thput = {}
    for port in range(nPort):
        filename = file_pre + "-p" + str(port) + ".csv"
        if not os.path.isfile(filename):
            continue

        with open(filename) as file:
            lines = file.readlines()
            if len(lines) <= 1:
                continue

            line1 = lines[1].split(',')
            line_1 = lines[-1].split(',')
            start0 = round(float(line1[0])*ns)
            end0 = round(float(line_1[1])*ns)
            inter = round(float(line1[1])*ns - start0)
            time = [t/ns for t in range(start0, end0+inter, inter)]

            for line in lines[1:]:
                line = line.split(',')
                if len(line) < 5:
                    continue
                start = float(line[0])*ns
                end = float(line[1])*ns
                prio = line[2]
                queue = line[3]
                read_rate = float(line[4])/Gbps

                if (port, prio, queue) not in read_thput.keys():
                    time_t = []
                    thput_t = [0]*len(time)
                    read_thput[(port, prio, queue)] = (time, thput_t)
                else:
                    read_thput[(port, prio, queue)][1][round((int(end)-start0)/inter)] = read_rate

    # read_throughput_plot
    if len(read_thput) == 0:
        return

    for key in read_thput.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)
        lp.plot(read_thput[key][0], read_thput[key][1], label=label)

        png = file_pre + label + '.png'
        png = png.removeprefix(data_dir + '/')
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def queue_usage_plot(file, id):
    df = pd.read_csv(file)

    grouped = df.groupby(['port', 'pri', 'queue'])

    result = {}

    for group_name, group_data in grouped:
        port, pri, queue = group_name
        key = (port, pri, queue)
        time_size_pairs = list(zip(group_data['time'], group_data['size']))
        result[key] = time_size_pairs

    for key, time_size_pairs in result.items():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Usage(MB)')
        port, pri, queue = key
        times, sizes = zip(*time_size_pairs)
        sizes_MB = [size / (1024 * 1024) for size in sizes]
        label = 'P' + str(port) + '-Pr' + str(pri) + '-Q' + str(queue)        
        lp.plot(times, sizes_MB, label=label)

        png = file + label + '.png'
        png = png.removeprefix(data_dir + '/')
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()


def queue_write_throughput_plot(file_pre, id):
    # Port/Queue throughput
    write_thput = {}
    for port in range(nPort):
        filename = file_pre + "-p"+ str(port) + ".csv"
        if not os.path.isfile(filename):
            continue

        with open(filename) as file:
            lines = file.readlines()
            if len(lines) <= 10:
                continue
            line1 = lines[1].split(',')
            line_1 = lines[-1].split(',')
            start0 = round(float(line1[0])*ns)
            end0 = round(float(line_1[1])*ns)
            inter = round(float(line1[1])*ns - start0)
            time = [t/ns for t in range(start0, end0+inter, inter)]

            for line in lines[1:]:
                line = line.split(',')
                if len(line) < 5:
                    continue
                start = float(line[0])*ns
                end = float(line[1])*ns
                prio = line[2]
                queue = line[3]
                write_rate = float(line[4][:-1])/Gbps

                if (port, prio, queue) not in write_thput.keys():
                    time_t = []
                    thput_t = [0]*len(time)
                    write_thput[(port, prio, queue)] = (time, thput_t)
                else:
                    write_thput[(port, prio, queue)][1][round((int(end)-start0)/inter)] = write_rate

    # write_throughput_plot
    if len(write_thput) == 0:
        return

    for key in write_thput.keys():
        lp = myplot.LineDashPlot()
        myplot.plt.xlabel('Time(s)')
        myplot.plt.ylabel('Throughput(Gbps)')
        port = key[0]
        prio = key[1]
        queue = key[2]
        label = 'P' + str(port) + '-Pr' + str(prio) + '-Q' + str(queue)

        lp.plot(write_thput[key][0], write_thput[key][1], label=label)

        png = file_pre + label + '.png'
        png = png.removeprefix(data_dir + '/')
        myplot.plt.savefig(os.path.join(savepath, png))
        myplot.plt.clf()

def packet_delay_histogram(filename, id):
    df = pd.read_csv(filename)

    read_latency = df['read_latency'].tolist()

    myplot.plt.figure(figsize=(10, 6))
    n, bins, patches = myplot.plt.hist(read_latency, bins=range(min(read_latency), max(read_latency) + 2, 2), 
                                weights=[1.0 / len(read_latency)] * len(read_latency), edgecolor='black')
    
    for i in range(len(n)):
        n[i] = n[i] * 100

    myplot.plt.hist(read_latency, bins=range(min(read_latency), max(read_latency) + 2, 2), 
             weights=[1.0 / len(read_latency)] * len(read_latency), edgecolor='black')

    myplot.plt.xlabel('Read Latency (cycles)')
    myplot.plt.ylabel('Frequency (%)')
    myplot.plt.title('Packet Delay Distribution (Normalized to Percentage)')
    
    png = f'packet-delay-{id}.png'
    myplot.plt.savefig(os.path.join(savepath, png))
    myplot.plt.clf()

############ main ###################
if len(sys.argv) > 1:
    print("input:", sys.argv[1:])
    data_dir = sys.argv[1]
    savepath = data_dir + '/fig'
else:
    print("No Input, use default data arg and output fig arg")

print("data dir {} and save path {}".format(data_dir, savepath))

### some file pre add
bf_file_pre = f'{data_dir}/buffer-usage-'
hbmth_file_pre = f'{data_dir}/hbm-throughput-'
pth_file_pre = f'{data_dir}/port-throughput-'
qth_file_pre = f'{data_dir}/queue-throughput-'
wcacheth_file_pre = f'{data_dir}/wcache-throughput-'
sramth_file_pre = f'{data_dir}/sram-throughput-'
qwcache_usage_file_pre = f'{data_dir}/queue-wcache-usage-'
qwcache_read_throughput_file_pre = f'{data_dir}/queue-wcache-read-throughput-'
qwcache_write_throughput_file_pre = f'{data_dir}/queue-wcache-write-throughput-'
qsram_usage_file_pre = f'{data_dir}/queue-sram-usage-'
qsram_read_throughput_file_pre = f'{data_dir}/queue-sram-read-throughput-'
qsram_write_throughput_file_pre = f'{data_dir}/queue-sram-write-throughput-'
qhbm_usage_file_pre = f'{data_dir}/queue-hbm-usage-'
qhbm_read_throughput_file_pre = f'{data_dir}/queue-hbm-read-throughput-'
qhbm_write_throughput_file_pre = f'{data_dir}/queue-hbm-write-throughput-'
queue_usage_file_pre = f'{data_dir}/queue-usage-'
dram_miss_file_pre = f'{data_dir}/dram-row-buffer-'
packet_delay_file_pre = f'{data_dir}/packet-delay-'

### main part.
if not os.path.exists(savepath):
    os.makedirs(savepath)

tcscene = 10
tccases = 30
subtccs = 10
subsubtccs = 10

for test in ['test3-tc']:
    for i in range(1, tcscene + 1):
        for j in range(1, tccases + 1):
            id = test + str(i) + "-" + str(j).zfill(2)
            bf_filename = bf_file_pre + id + ".csv"
            if os.path.isfile(bf_filename):
                buffer_usage_plot(bf_filename, id)
                
            hbm_filename = hbmth_file_pre + id + ".csv"
            dram_miss_filename = dram_miss_file_pre + id + ".csv"
            if os.path.isfile(hbm_filename):
                hbm_throughput_plot(hbm_filename, dram_miss_filename, id)
            
            packet_delay_filename = packet_delay_file_pre + id + ".csv"
            if os.path.isfile(packet_delay_filename):
                packet_delay_histogram(packet_delay_filename, id)
    
            wcache_filename = wcacheth_file_pre + id + ".csv"
            if os.path.isfile(wcache_filename):
                wcache_throughput_plot(wcache_filename, id)

            sram_filename = sramth_file_pre + id + ".csv"
            if os.path.isfile(sram_filename):
                sram_throughput_plot(sram_filename, id)
            
            queue_usage_file = queue_usage_file_pre + id + ".csv"
            if os.path.isfile(queue_usage_file):
                print("find queue_usage_file.")
                queue_usage_plot(queue_usage_file, id)

            # queue level wcache Usage Plot.
            q_file_pre = qth_file_pre + id
            queue_throughput_plot(q_file_pre, id)

            qwcache_usage_file_pre_t = qwcache_usage_file_pre + id
            queue_wcache_usage_plot(qwcache_usage_file_pre_t, id)

            qsram_usage_file_pre_t = qsram_usage_file_pre + id
            queue_sram_usage_plot(qsram_usage_file_pre_t, id)

            qhbm_usage_file_pre_t = qhbm_usage_file_pre + id
            queue_hbm_usage_plot(qhbm_usage_file_pre_t, id)

            qwcache_read_throughput_file_pre_t = qwcache_read_throughput_file_pre + id
            qwcache_write_throughput_file_pre_t = qwcache_write_throughput_file_pre + id
            queue_read_throughput_plot(qwcache_read_throughput_file_pre_t, id)
            queue_write_throughput_plot(qwcache_write_throughput_file_pre_t, id)
            queue_read_write_throughput_plot(qwcache_read_throughput_file_pre_t, qwcache_write_throughput_file_pre_t, id, "wcache")

            qsram_read_throughput_file_pre_t = qsram_read_throughput_file_pre + id
            qsram_write_throughput_file_pre_t = qsram_write_throughput_file_pre + id
            queue_read_throughput_plot(qsram_read_throughput_file_pre_t, id)
            queue_write_throughput_plot(qsram_write_throughput_file_pre_t, id)
            queue_read_write_throughput_plot(qsram_read_throughput_file_pre_t, qsram_write_throughput_file_pre_t, id, "sram")

            qhbm_read_throughput_file_pre_t = qhbm_read_throughput_file_pre + id
            qhbm_write_throughput_file_pre_t = qhbm_write_throughput_file_pre + id
            queue_read_throughput_plot(qhbm_read_throughput_file_pre_t, id)
            queue_write_throughput_plot(qhbm_write_throughput_file_pre_t, id)
            queue_read_write_throughput_plot(qhbm_read_throughput_file_pre_t, qhbm_write_throughput_file_pre_t, id, "hbm")
                
            for k in range(1, subtccs + 1):
                id = test + str(i) + "-" + str(j).zfill(2) + "-" + str(k).zfill(2)
                bf_filename = bf_file_pre + id + ".csv"
                if os.path.isfile(bf_filename):
                    buffer_usage_plot(bf_filename, id)
                    
                hbm_filename = hbmth_file_pre + id + ".csv"
                if os.path.isfile(hbm_filename):
                    hbm_throughput_plot(hbm_filename, id) 

                wcache_filename = wcacheth_file_pre + id + ".csv"
                if os.path.isfile(wcache_filename):
                    wcache_throughput_plot(wcache_filename, id)

                sram_filename = sramth_file_pre + id + ".csv"
                if os.path.isfile(sram_filename):
                    sram_throughput_plot(sram_filename, id)
                    
                q_file_pre = qth_file_pre + id
                queue_throughput_plot(q_file_pre, id)

                qwcache_usage_file_pre_t = qwcache_usage_file_pre + id
                queue_wcache_usage_plot(qwcache_usage_file_pre_t, id)

                qsram_usage_file_pre_t = qsram_usage_file_pre + id
                queue_sram_usage_plot(qsram_usage_file_pre_t, id)

                qhbm_usage_file_pre_t = qhbm_usage_file_pre + id
                queue_hbm_usage_plot(qhbm_usage_file_pre_t, id)

                qwcache_read_throughput_file_pre_t = qwcache_read_throughput_file_pre + id
                qwcache_write_throughput_file_pre_t = qwcache_write_throughput_file_pre + id
                queue_read_throughput_plot(qwcache_read_throughput_file_pre_t, id)
                queue_write_throughput_plot(qwcache_write_throughput_file_pre_t, id)

                qsram_read_throughput_file_pre_t = qsram_read_throughput_file_pre + id
                qsram_write_throughput_file_pre_t = qsram_write_throughput_file_pre + id
                queue_read_throughput_plot(qsram_read_throughput_file_pre_t, id)
                queue_write_throughput_plot(qsram_write_throughput_file_pre_t, id)

                qhbm_read_throughput_file_pre_t = qhbm_read_throughput_file_pre + id
                qhbm_write_throughput_file_pre_t = qhbm_write_throughput_file_pre + id
                queue_read_throughput_plot(qhbm_read_throughput_file_pre_t, id)
                queue_write_throughput_plot(qhbm_write_throughput_file_pre_t, id)
