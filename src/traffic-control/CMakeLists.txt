build_lib(
  LIBNAME traffic-control
  SOURCE_FILES
    helper/queue-disc-container.cc
    helper/traffic-control-helper.cc
    model/cobalt-queue-disc.cc
    model/codel-queue-disc.cc
    model/fifo-queue-disc.cc
    model/fq-cobalt-queue-disc.cc
    model/fq-codel-queue-disc.cc
    model/fq-pie-queue-disc.cc
    model/mq-queue-disc.cc
    model/packet-filter.cc
    model/pfifo-fast-queue-disc.cc
    model/pie-queue-disc.cc
    model/prio-queue-disc.cc
    model/queue-disc.cc
    model/red-queue-disc.cc
    model/tbf-queue-disc.cc
    model/drr-queue-disc.cc
    model/htbf-queue-disc.cc
    model/traffic-control-layer.cc
    ## hybrid buffer
    ### helper
    helper/traffic-manager-helper.cc
    ### traffic manager
    model/traffic-manager-config.cc
    model/traffic-manager.cc
    ### off chip buffer
    model/off-chip-buffer.cc
    model/dram-bundle.cc
    ### on chip buffer
    model/on-chip-buffer.cc
    ### voq
    model/virtual-output-queue-manager.cc
    model/virtual-output-queue.cc
    model/hybrid-virtual-output-queue.cc
    model/themis-virtual-output-queue.cc
    model/themis-fifo-queue.cc
    model/unified-virtual-output-queue.cc
    ### eviction control
    model/eviction-control.cc
    model/bandwidth-aware-eviction-control.cc
    model/dt-bandwidth-aware-eviction-control.cc
    model/DT-eviction-control.cc
    model/occamy-eviction-control.cc
    model/pushout-eviction-control.cc
    model/themis-eviction-control.cc
    ### admission control
    model/admission-control.cc
    model/DT-admission-control.cc
    model/occamy-admission-control.cc
    model/pushout-admission-control.cc
    model/bandwidth-aware-admission-control.cc
    model/themis-admission-control.cc
    ### scheduler
    model/credit-scheduler.cc
    model/dram-scheduler.cc
    ### queue
    model/output-queue-disc.cc
    model/output-queue-manager.cc
    model/pifo-queue.cc
  HEADER_FILES
    helper/queue-disc-container.h
    helper/traffic-control-helper.h
    model/cobalt-queue-disc.h
    model/codel-queue-disc.h
    model/fifo-queue-disc.h
    model/fq-cobalt-queue-disc.h
    model/fq-codel-queue-disc.h
    model/fq-pie-queue-disc.h
    model/mq-queue-disc.h
    model/packet-filter.h
    model/pfifo-fast-queue-disc.h
    model/pie-queue-disc.h
    model/prio-queue-disc.h
    model/queue-disc.h
    model/red-queue-disc.h
    model/tbf-queue-disc.h
    model/drr-queue-disc.h
    model/htbf-queue-disc.h
    model/traffic-control-layer.h
    ## hybrid buffer
    ### helper
    helper/traffic-manager-helper.h
    ### traffic manager
    model/traffic-manager-config.h
    model/traffic-manager.h
    ### off chip buffer
    model/off-chip-buffer.h
    model/dram-bundle.h
    ### on chip buffer
    model/on-chip-buffer.h
    ### voq
    model/virtual-output-queue-manager.h
    model/virtual-output-queue.h
    model/hybrid-virtual-output-queue.h
    model/themis-virtual-output-queue.h
    model/themis-fifo-queue.h
    model/unified-virtual-output-queue.h
    ### eviction control
    model/eviction-control.h
    model/bandwidth-aware-eviction-control.h
    model/dt-bandwidth-aware-eviction-control.h
    model/DT-eviction-control.h
    model/occamy-eviction-control.h
    model/pushout-eviction-control.h
    model/themis-eviction-control.h
    ### admission control
    model/admission-control.h
    model/DT-admission-control.h
    model/occamy-admission-control.h
    model/pushout-admission-control.h
    model/bandwidth-aware-admission-control.h
    model/themis-admission-control.h
    ### scheduler
    model/credit-scheduler.h
    model/dram-scheduler.h
    ### queue
    model/output-queue-disc.h
    model/output-queue-manager.h
    model/pifo-queue.h
  LIBRARIES_TO_LINK ${libnetwork}
                    ${libcore}
  TEST_SOURCES
    test/adaptive-red-queue-disc-test-suite.cc
    test/cobalt-queue-disc-test-suite.cc
    test/codel-queue-disc-test-suite.cc
    test/fifo-queue-disc-test-suite.cc
    test/pie-queue-disc-test-suite.cc
    test/prio-queue-disc-test-suite.cc
    test/queue-disc-traces-test-suite.cc
    test/red-queue-disc-test-suite.cc
    test/tbf-queue-disc-test-suite.cc
    test/drr-queue-disc-test-suite.cc
    test/htbf-queue-disc-test-suite.cc
    test/dram-scheduler-test-suite.cc
    test/bandwidth-aware-control-test-suite.cc
    test/dt-control-test-suite.cc
    test/occamy-admission-control-test-suite.cc
    test/pushout-control-test-suite.cc
    test/themis-control-test-suite.cc
    test/tc-flow-control-test-suite.cc
)
