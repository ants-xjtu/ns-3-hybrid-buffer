set(backbone_common_sources
  ../applications/traffic-matrix-app-helper.cc
  ../applications/matrix-udp-application.cc
  ../applications/incremental-udp-application.cc
  ../applications/relative-port-traffic-loader.cc
  ../applications/traffic-matrix-scenario.cc
  ../helper/matrix-star-sim-helper.cc
  ../helper/relative-port-udp-star-sim-helper.cc
  ../helper/sim-helper.cc
  ../helper/star-sim-helper.cc
  ../helper/star-sim-base.cc
  ../helper/topology-config.cc
  ../helper/topology-star-config.cc
)

set(backbone_common_headers
  ../applications/traffic-matrix-app-helper.h
  ../applications/matrix-udp-application.h
  ../applications/incremental-udp-application.h
  ../applications/relative-port-traffic-loader.h
  ../applications/traffic-matrix-scenario.h
  ../helper/matrix-star-sim-helper.h
  ../helper/relative-port-udp-star-sim-helper.h
  ../helper/sim-helper.h
  ../helper/star-sim-helper.h
  ../helper/star-sim-base.h
  ../helper/topology-config.h
)

set(backbone_libraries
  ${libcore}
  ${libinternet}
  ${libpoint-to-point}
  ${libflow-monitor}
  ${libapplications}
  ${libtraffic-control}
)

build_example(
  NAME star-sim-backbone-matrix
  SOURCE_FILES
    star-sim-backbone-matrix.cc
    ${backbone_common_sources}
  HEADER_FILES
    ${backbone_common_headers}
  LIBRARIES_TO_LINK
    ${backbone_libraries}
)

build_example(
  NAME star-sim-backbone-trace
  SOURCE_FILES
    star-sim-backbone-trace.cc
    ${backbone_common_sources}
  HEADER_FILES
    ${backbone_common_headers}
  LIBRARIES_TO_LINK
    ${backbone_libraries}
)
