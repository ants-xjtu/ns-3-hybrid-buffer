import os
import sys
import xml.etree.ElementTree as etree
import prettytable as pt
import seaborn as sns
import numpy as np
import pandas as pd
import math
sys.path.append("../../../../utils/plot")
import plot as myplot
import pandas as pd
myplot.plt.rcParams.update({'figure.max_open_warning': 0})
import csv
from collections import namedtuple

data = {}
data_array = {}
# method_array = ["DT-1.0", "PUSHOUT-1.0", "pBuffer-1.0", "DT-8.0", "pBuffer-8.0"]
# method_array = ["DT-1.0", "DT-8.0", "pBuffer-1.0","pBuffer-8.0"]
# method_array = ["DT-1.0", "DT-2.0", "DT-4.0", "DT-8.0", "DT-16.0"]
method_array = ["DT-1.0", "DT-2.0", "DT-4.0", "DT-8.0"]
# method_array = ["DT-1.0", "pBuffer-1.0", "pBuffer-2.0","pBuffer-4.0", "pBuffer-8.0"]
# method_array = ["DT-1.0", "DT-4.0"]
# method_array = ["DT-1.0", "pBuffer-1.0","pBuffer-2.0","pBuffer-4.0","pBuffer-8.0","pBuffer-16.0", "pBuffer-0.25", "pBuffer-0.5"]
# tcp_protocol_array = ["DCTCP", "CUBIC","HPCC", "POWERTCP", "THETAPOWERTCP"]
# tcp_protocol_array = ["DCTCP","TIMELY","HPCC","THETAPOWERTCP"]
tcp_protocol_array = ["DCTCP", "TIMELY"]
# tcp_protocol_array = ["RENO"]
# web_load_array = ["0.1", "0.2", "0.3", "0.4", "0.5", "0.6","0.7", "0.8", "0.9"]
# web_load_array = ["0.7"]
# web_load_array = ["0.3", "0.4", "0.5", "0.6","0.7", "0.8"]
web_load_array = ["0.1", "0.3", "0.5","0.7", "0.9"]
# web_load_array = ["0.4"]
request_size_rate_array = ["0.1", "0.2", "0.3", "0.4", "0.5", "0.6","0.7", "0.8", "0.9", "1.0"]
# request_size_rate_array = ["0.1", "0.2", "0.3", "0.4", "0.5", "0.6","0.7", "0.8", "0.9"]
# request_size_rate_array = ["1.0", "2.0", "3.0", "4.0", "5.0", "6.0","7.0", "8.0", "9.0", "10."]
# request_size_rate_array = ["0.5"]
# request_flow_rate_array = ["2.00", "20.0"]
request_flow_rate_array = ["2.00"]
# buffer_size_array = ["2097152"]
buffer_size_array = ["471859"]
queue_num_array = ["3", "8"]
# queue_num_array = ["2"]
# performance_parameter = ["query_QCT_ave", "query_QCT_99th",
#                         "query_pkt_loss_rate", "query_FCT_ave", "query_FCT_99th", 
#                         "web_pkt_loss_rate", "web_FCT_ave" ,"web_FCT_99th", 
#                         "small_web_pkt_loss_rate", "small_web_FCT_ave" ,"small_web_FCT_99th", 
#                         "medium_web_pkt_loss_rate", "medium_web_FCT_ave" ,"medium_web_FCT_99th",
#                         "large_web_pkt_loss_rate", "large_web_FCT_ave" ,"large_web_FCT_99th"]
performance_parameter = ["query_QCT_ave", "query_QCT_99th"]

# alpha_array = ["0.25", "0.5", "1.0", "2.0", "4.0", "8.0", "16.0"]
alpha_array = ["1.0","2.0", "4.0", "8.0"]

FCTpair = namedtuple('FCTpair', ['FlowSize', 'FCT'])
QCTpair = namedtuple('QCTpair', ['Senders', 'TotalFlowSize', 'FCT'])


def percentile_index_lower(count, fraction):
    return max(0, math.floor(count * fraction) - 1)

def parse_one_xml(file_name, id):
    print()
    print(file_name)
    root = etree.parse(file_name).getroot()
    flow_stats = root[0]
    ipv4_flow_classifier = root[1]
    flow_dict = {}
    zhengxiangflow = 0
    for child in ipv4_flow_classifier:
        flow_id = child.attrib["flowId"]
        src_ip = child.attrib["sourceAddress"]
        dst_ip = child.attrib["destinationAddress"]
        protocol = child.attrib["protocol"]
        src_port = child.attrib["sourcePort"]
        dst_port = child.attrib["destinationPort"]
        flow_key = (src_ip, dst_ip, src_port, dst_port, protocol)

        index = int(flow_id) - 1
        flow_stats_attr = flow_stats[index].attrib
        start_time = float(flow_stats_attr["timeFirstTxPacket"].replace("+","").replace("ns",""))
        stop_time = float(flow_stats_attr["timeLastRxPacket"].replace("+","").replace("ns",""))
        loss_packets = int(flow_stats_attr["lostPackets"])
        receive_packets = int(flow_stats_attr["rxPackets"])
        receive_bytes = int(flow_stats_attr["rxBytes"])

        complete_time = stop_time - start_time

        flow_dict[flow_key] = {}
        flow_dict[flow_key]["startTime"] = start_time
        flow_dict[flow_key]["stopTime"] = stop_time
        flow_dict[flow_key]["completeTime"] = complete_time
        flow_dict[flow_key]["isPositive"] = "UDP"   #   the first set Flase, we can delete
        flow_dict[flow_key]["lostPackets"] = loss_packets
        flow_dict[flow_key]["rxPackets"] = receive_packets
        flow_dict[flow_key]["rxBytes"] = receive_bytes
        flow_dict[flow_key]["flowid"] = int(flow_id)

        opposite_flow_key = (dst_ip, src_ip, dst_port, src_port, protocol)
        if opposite_flow_key in flow_dict.keys():
            # if(flow_dict[flow_key]["startTime"] < flow_dict[opposite_flow_key]["startTime"]):
            if(flow_dict[flow_key]["flowid"] < flow_dict[opposite_flow_key]["flowid"]):
                flow_dict[flow_key]["isPositive"] = "TCP-TRUE"
                flow_dict[opposite_flow_key]["isPositive"] = "TCP-FALSE"
            else:
                flow_dict[flow_key]["isPositive"] = "TCP-FALSE"
                flow_dict[opposite_flow_key]["isPositive"] = "TCP-TRUE"
                    
            # print(flow_key," ",flow_dict[flow_key]["startTime"]," ",flow_dict[flow_key]["isPositive"]," ", flow_dict[flow_key]["flowid"] )
            # print(opposite_flow_key," ",flow_dict[opposite_flow_key]["startTime"], " ", flow_dict[opposite_flow_key]["isPositive"], " ", flow_dict[opposite_flow_key]["flowid"])
            zhengxiangflow = zhengxiangflow+1

    print("flow no: ", len(flow_dict))
    print("zhengxiangflow: ", zhengxiangflow)
    # query msg
    loss_packets_sum = 0
    receive_packets_sum = 0
    burst_count = 0
    FCT = []
    QCT = {}
    test=0
    for flow_key, flow_value in flow_dict.items():
        dst_port = int(flow_key[3])
        dst_ip = flow_key[1]
        if flow_value["isPositive"] == "TCP-TRUE" :
            if dst_port < 20000:
                continue
            
            burst_count = burst_count + 1
            loss_packets_sum = loss_packets_sum + flow_value["lostPackets"]
            receive_packets_sum = receive_packets_sum + flow_value["rxPackets"]
            FCT.append(flow_value["completeTime"])
            qct_key = (dst_ip, flow_value["startTime"])
            if qct_key not in QCT.keys():
                QCT[qct_key] = QCTpair(Senders=1, TotalFlowSize=flow_dict[flow_key]["rxBytes"], FCT=flow_dict[flow_key]["completeTime"])
            else:
                QCT[qct_key] = QCTpair(
                    Senders=QCT[qct_key].Senders + 1,
                    TotalFlowSize=QCT[qct_key].TotalFlowSize + flow_dict[flow_key]["rxBytes"],
                    FCT=max(QCT[qct_key].FCT, flow_dict[flow_key]["completeTime"])
                )
    ans = {}
    
    print("Query Length: {}".format(len(QCT)))

    if len(QCT) > 100:
        QCT_list = []
        for key, value in QCT.items():
            print("qct_key: {}, qctvalue: {}".format(key, value))
            QCT_list.append(value)

        QCT_list.sort()
        QCT_99th_index = percentile_index_lower(len(QCT_list), 0.99)
        ans["query_QCT_ave"] = np.mean(QCT_list)
        ans["query_QCT_99th"] = QCT_list[QCT_99th_index]

        print("burst_count: ", burst_count)
        print(len(QCT))
        sorted_pairs_by_TotalFlowSize = sorted(QCT_list, key=lambda x: x.TotalFlowSize)
        qctPlot(sorted_pairs_by_TotalFlowSize, id)
        

        print("burst loss: " + str(loss_packets_sum))
        print("burst receive: " + str(receive_packets_sum))
    
        #============================================================
        try:
            ans["query_pkt_loss_rate"] = loss_packets_sum/receive_packets_sum
            print("receive_packets:" + str(receive_packets_sum))
        except:
            ans["query_pkt_loss_rate"] = 0
        #============================================================
        FCT.sort()
        FCT_99th_index = percentile_index_lower(len(FCT), 0.99)
        # print(FCT_99th_index)
        ans["query_FCT_ave"] = np.mean(FCT)
        ans["query_FCT_99th"] = FCT[FCT_99th_index]
        print("burst flow: ", end=" ")
        print(len(FCT))

    # web msg====================================================================================
    loss_packets_sum = 0
    receive_packets_sum = 0
    FCT = []
    FlowStats = []
    for flow_key, flow_value in flow_dict.items():
        dst_port = int(flow_key[3])
        dst_ip = flow_key[1]
        if flow_value["isPositive"] == "TCP-TRUE" :
            if dst_port < 20000:
                loss_packets_sum = loss_packets_sum + flow_value["lostPackets"]
                receive_packets_sum = receive_packets_sum + flow_value["rxPackets"]
                FCT.append(flow_value["completeTime"])
                FlowStats.append(FCTpair(flow_value["rxBytes"], flow_value["completeTime"]))
                # print(flow_key, end=" ")
                # print(flow_value["completeTime"], " ", flow_value["startTime"], " ", flow_value["stopTime"])
    print("web loss: " + str(loss_packets_sum))
    print("web receive: " + str(receive_packets_sum))
    try:
        ans["web_pkt_loss_rate"] = loss_packets_sum/receive_packets_sum
    except:
        ans["web_pkt_loss_rate"] = 0

    sorted_pairs_by_FlowSize = sorted(FlowStats, key=lambda x: x.FlowSize) 
    fctPlot(sorted_pairs_by_FlowSize, id)
    FCT.sort()
    FCT_99th_index = percentile_index_lower(len(FCT), 0.99)
    ans["web_FCT_ave"] = np.mean(FCT)
    ans["web_FCT_99th"] = FCT[FCT_99th_index]

    print("web count: ", len(FCT))

    #============================================================
    loss_packets_sum = 0
    receive_packets_sum = 0
    FCT = []
    for flow_key, flow_value in flow_dict.items():
        dst_port = int(flow_key[3])
        dst_ip = flow_key[1]
        if flow_value["isPositive"] == "TCP-TRUE" :
            if dst_port < 20000 and flow_value["rxBytes"] <= 100000:
              
                loss_packets_sum = loss_packets_sum + flow_value["lostPackets"]
                receive_packets_sum = receive_packets_sum + flow_value["rxPackets"]
                FCT.append(flow_value["completeTime"])
    
    try:
        ans["small_web_pkt_loss_rate"] = loss_packets_sum/receive_packets_sum
    except:
        ans["small_web_pkt_loss_rate"] = 0
    FCT.sort()
    FCT_99th_index = percentile_index_lower(len(FCT), 0.99)
    ans["small_web_FCT_ave"] = np.mean(FCT)
    ans["small_web_FCT_99th"] = FCT[FCT_99th_index]
    

    #============================================================
    loss_packets_sum = 0
    receive_packets_sum = 0
    FCT = []
    for flow_key, flow_value in flow_dict.items():
        dst_port = int(flow_key[3])
        dst_ip = flow_key[1]
        if flow_value["isPositive"] == "TCP-TRUE" :
            if dst_port < 20000 and flow_value["rxBytes"] > 100000 and flow_value["rxBytes"] <= 10000000:
              
                loss_packets_sum = loss_packets_sum + flow_value["lostPackets"]
                receive_packets_sum = receive_packets_sum + flow_value["rxPackets"]
                FCT.append(flow_value["completeTime"])
    
    try:
        ans["medium_web_pkt_loss_rate"] = loss_packets_sum/receive_packets_sum
    except:
        ans["medium_web_pkt_loss_rate"] = 0
    FCT.sort()
    FCT_99th_index = percentile_index_lower(len(FCT), 0.99)
    ans["medium_web_FCT_ave"] = np.mean(FCT)
    ans["medium_web_FCT_99th"] = FCT[FCT_99th_index]

    #============================================================
    loss_packets_sum = 0
    receive_packets_sum = 0
    FCT = []
    for flow_key, flow_value in flow_dict.items():
        dst_port = int(flow_key[3])
        dst_ip = flow_key[1]
        if flow_value["isPositive"] == "TCP-TRUE" :
            if dst_port < 20000 and  flow_value["rxBytes"] > 10000000:
              
                loss_packets_sum = loss_packets_sum + flow_value["lostPackets"]
                receive_packets_sum = receive_packets_sum + flow_value["rxPackets"]
                FCT.append(flow_value["completeTime"])
    
    try:
        ans["large_web_pkt_loss_rate"] = loss_packets_sum/receive_packets_sum
    except:
        ans["large_web_pkt_loss_rate"] = 0
    FCT.sort()
    FCT_99th_index = percentile_index_lower(len(FCT), 0.99)
    ans["large_web_FCT_ave"] = np.mean(FCT)
    ans["large_web_FCT_99th"] = FCT[FCT_99th_index]

    return ans

def fctPlot (fct, id):
    FlowSizes = [FCTpair.FlowSize / 1024 for FCTpair in fct]
    FCTs = [FCTpair.FCT / 1000  for FCTpair in fct]

    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT(mricos)')

    lp.plot(FlowSizes, FCTs, label="FCT")

    png = 'FCT-' + id + '.png'
    myplot.plt.savefig(os.path.join(data_dir, png))
    myplot.plt.clf()

def qctPlot(qct, id):
    Sender = [QCTpair.Senders for QCTpair in qct]
    FlowSizes = [QCTpair.TotalFlowSize / 1024 for QCTpair in qct]
    FCTs = [QCTpair.FCT / 1000 for QCTpair in qct]

    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT(micros)')

    lp.plot(FlowSizes, FCTs, label=str(Sender[0]))

    png = 'QCT-' + id + '.png'
    myplot.plt.savefig(os.path.join(data_dir, png))
    myplot.plt.clf()
    

tcscene = 15
tccases = 15
tcsubcs = 8

if __name__ == '__main__':

    if len(sys.argv) >= 1:
        print("input:", sys.argv[1:])
        data_dir = sys.argv[1]
        fpre = data_dir + '/flow-monitor-test-tc'

    print("fpre is {}".format(fpre))
    
    for i in range(1, tcscene + 1):
        for j in range(1, tccases + 1):    
            filename = fpre + str(i) + "-" + str(j).zfill(2) + ".xml"
            if os.path.isfile(filename):
                print(fpre + str(i) + "-" + str(j).zfill(2) + ":")
                id = str(i) + "-" + str(j).zfill(2)
                ans = parse_one_xml(filename, id)
                print("==================")
                print("=======ans========")
                print(ans)
    
