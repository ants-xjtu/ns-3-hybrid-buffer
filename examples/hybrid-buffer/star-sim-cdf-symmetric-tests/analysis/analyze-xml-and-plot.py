import sys
import os
sys.path.append("./flowmonitor.py")
sys.path.append("../../../../utils/plot")
import plot as myplot
from flowmonitor import XmlParser

myplot.plt.rcParams.update({'font.size': 10})

tcscene = 15
tccases = 15
tcsubcs = 8

def fct_plot (fct_df1, fct_df2, id):
    FCT_avg1 = fct_df1['avg']
    FCT_median1 = fct_df1['median']
    FCT_90th1 = fct_df1['90th']
    FCT_99th1 = fct_df1['99th']
    
    FCT_avg2 = fct_df2['avg']
    FCT_median2 = fct_df2['median']
    FCT_90th2 = fct_df2['90th']
    FCT_99th2 = fct_df2['99th']

    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT_Avg')

    ## avg
    lp.plot(fct_df1.index, FCT_avg1, label="FCT_avg" + algorithm1)
    lp.plot(fct_df2.index, FCT_avg2, label="FCT_avg" + algorithm2)
    myplot.plt.xticks(fct_df1.index, fct_df1['flowsize_label'], rotation=45)


    png = 'FCT-avg' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()
    
    ## median
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT_Median')
    lp.plot(fct_df1.index, FCT_median1, label="FCT_median" + algorithm1)
    lp.plot(fct_df2.index, FCT_median2, label="FCT_median" + algorithm2)
    myplot.plt.xticks(fct_df1.index, fct_df1['flowsize_label'], rotation=45)

    png = 'FCT-median' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()

    ## 90th
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT_90th')
    lp.plot(fct_df1.index, FCT_90th1, label="FCT_90th" + algorithm1)
    lp.plot(fct_df2.index, FCT_90th2, label="FCT_90th" + algorithm2)
    myplot.plt.xticks(fct_df1.index, fct_df1['flowsize_label'], rotation=45)

    png = 'FCT_90th' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()
    
    ## 99th
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('FlowSize(KB)')
    myplot.plt.ylabel('FCT_99th')
    lp.plot(fct_df1.index, FCT_99th1, label="FCT_99th" + algorithm1)
    lp.plot(fct_df2.index, FCT_99th2, label="FCT_99th" + algorithm2)
    myplot.plt.xticks(fct_df1.index, fct_df1['flowsize_label'], rotation=45)

    png = 'FCT_99th' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()

def qct_plot(qct_df1, qct_df2, id):
    QlowSizes1 = qct_df1['flowsize_label']
    QCT_avg1 = qct_df1['avg']
    QCT_median1 = qct_df1['median']
    QCT_90th1 = qct_df1['90th']
    QCT_99th1 = qct_df1['99th']

    QlowSizes2 = qct_df2['flowsize_label']
    QCT_avg2 = qct_df2['avg']
    QCT_median2 = qct_df2['median']
    QCT_90th2 = qct_df2['90th']
    QCT_99th2 = qct_df2['99th']

    ## avg
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('QueryFlowSize(KB)')
    myplot.plt.ylabel('QCT_Avg')
    lp.plot(qct_df1.index, QCT_avg1, label="QCT_avg" + algorithm1)
    lp.plot(qct_df2.index, QCT_avg2, label="QCT_avg" + algorithm2)
    myplot.plt.xticks(qct_df1.index, qct_df1['flowsize_label'], rotation=45)

    png = 'QCT-avg' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()
    
    ## median
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('QueryFlowSize(KB)')
    myplot.plt.ylabel('QCT_Median')
    lp.plot(qct_df1.index, QCT_median1, label="QCT_median" + algorithm1)
    lp.plot(qct_df2.index, QCT_median2, label="QCT_median" + algorithm2)
    myplot.plt.xticks(qct_df1.index, qct_df1['flowsize_label'], rotation=45)

    png = 'QCT-median' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()

    ## 90th
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('QueryFlowSize(KB)')
    myplot.plt.ylabel('QCT_90th')
    lp.plot(qct_df1.index, QCT_90th1, label="QCT_90th" + algorithm1)
    lp.plot(qct_df2.index, QCT_90th2, label="QCT_90th" + algorithm2)
    myplot.plt.xticks(qct_df1.index, qct_df1['flowsize_label'], rotation=45)

    png = 'QCT_90th' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()
    
    ## 99th
    lp = myplot.LineDashPlot()
    myplot.plt.xlabel('QueryFlowSize(KB)')
    myplot.plt.ylabel('QCT_99th')
    lp.plot(qct_df1.index, QCT_99th1, label="QCT_99th" + algorithm1)
    lp.plot(qct_df2.index, QCT_99th2, label="QCT99th" + algorithm2)
    myplot.plt.xticks(qct_df1.index, qct_df1['flowsize_label'], rotation=45)

    png = 'QCT_99th' + tc1 + '.png'
    myplot.plt.savefig(os.path.join("./fig", png))
    myplot.plt.clf()

def analyzeFCT(parser1, parser2):
    print("==================")
    print("=======FCT========")
    fct_flow1 = parser1.get_fct_flowsize()
    fct_flow2 = parser2.get_fct_flowsize()
    fct_plot (fct_flow1, fct_flow2, id)
    fct_breakdown1 = parser1.get_fct_breakdown()
    fct_breakdown2 = parser2.get_fct_breakdown()
    print("==================")
    print("=======FCT1{}========".format(data_dir1))
    print(fct_flow1)
    print(fct_breakdown1)
    print("==================")
    print("=======FCT2{}========".format(data_dir2))
    print(fct_flow2)
    print(fct_breakdown2)

def analyzeQCT(parser1, parser2):
    print("==================")
    print("=======QCT========")
    parser1.group_by_qct()
    parser2.group_by_qct()
    qct_flow1 = parser1.get_qct_flowsize()
    qct_flow2 = parser2.get_qct_flowsize()
    qct_plot (qct_flow1, qct_flow2, id)

    qct_breakdown1 = parser1.get_qct_breakdown()
    qct_breakdown2 = parser1.get_qct_breakdown()
    print("==================")
    print("=======QCT{}========".format(data_dir1))
    print(qct_flow1)
    print(qct_breakdown1)
    print("==================")
    print("=======QCT{}========".format(data_dir2))
    print(qct_flow2)
    print(qct_breakdown2)

if __name__ == '__main__':
    if len(sys.argv) >= 1:
        print("input:", sys.argv[1:])
        data_dir1 = sys.argv[1]
        fpre1 = data_dir1 + '/flow-monitor-test-tc'
        data_dir2 = sys.argv[2]
        fpre2 = data_dir2 + '/flow-monitor-test-tc'

    
    (filepath1, tc1) = os.path.split(data_dir1)
    (filepath2, tc2) = os.path.split(data_dir2)
    (_, algorithm1) = os.path.split(filepath1)
    (_, algorithm2) = os.path.split(filepath2)
    print("fpre1 is {}".format(fpre1))
    print("fpre2 is {}".format(fpre1))
    
    for i in range(1, tcscene + 1):
        for j in range(1, tccases + 1):    
            filename1 = fpre1 + str(i) + "-" + str(j).zfill(2) + ".xml"
            filename2 = fpre2 + str(i) + "-" + str(j).zfill(2) + ".xml"
            if os.path.isfile(filename1) and os.path.isfile(filename2):
                print(fpre1 + str(i) + "-" + str(j).zfill(2) + ":")
                id = str(i) + "-" + str(j).zfill(2)
                parser1 = XmlParser(filename1)
                parser2 = XmlParser(filename2)
                
                analyzeFCT(parser1, parser2)
                analyzeQCT(parser1, parser2)


                
