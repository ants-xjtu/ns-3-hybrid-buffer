# Get all files in dir.
file(GLOB test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/[^.]*.cc)

# Return early if no sources in the dir.
list(LENGTH test_sources number_sources)
if(number_sources EQUAL 0)
  return()
endif()

set(test_src)
foreach(source_file ${test_sources})
  file(READ ${source_file} source_file_contents)
  string(REGEX MATCHALL "main[(| (]" main_position "${source_file_contents}")
  if(CMAKE_MATCH_0)
    set(test_src ${source_file})

    if(NOT test_src)
      return()
    endif()

  get_filename_component(src_name_we ${test_src} NAME_WE)
  get_filename_component(src_name ${test_src} NAME)

  build_example(
    NAME ${src_name_we}
    SOURCE_FILES
        ${src_name}
        ../applications/ai-workload-scenario.cc
        ../applications/ai-workload-generator.cc
        ../applications/ai-workload-helper.cc
        ../applications/ai-workload-scheduler.cc
        ../applications/ai-workload-tracker.cc
        ../applications/traffic-matrix-app-helper.cc
        ../applications/matrix-udp-application.cc
        ../applications/incremental-udp-application.cc
        ../applications/relative-port-traffic-loader.cc
        ../applications/traffic-matrix-scenario.cc
        ../helper/ai-workload-star-sim-helper.cc
        ../helper/matrix-star-sim-helper.cc
        ../helper/relative-port-udp-star-sim-helper.cc
        ../helper/sim-helper.cc
        ../helper/star-sim-helper.cc
        ../helper/star-sim-base.cc
    HEADER_FILES
        ../applications/ai-workload-scenario.h
        ../applications/ai-workload-generator.h
        ../applications/ai-workload-helper.h
        ../applications/ai-workload-scheduler.h
        ../applications/ai-workload-tracker.h
        ../applications/traffic-matrix-app-helper.h
        ../applications/matrix-udp-application.h
        ../applications/incremental-udp-application.h
        ../applications/relative-port-traffic-loader.h
        ../applications/traffic-matrix-scenario.h
        ../helper/ai-workload-star-sim-helper.h
        ../helper/matrix-star-sim-helper.h
        ../helper/relative-port-udp-star-sim-helper.h
        ../helper/sim-helper.h
        ../helper/star-sim-helper.h
        ../helper/star-sim-base.h
    LIBRARIES_TO_LINK
        ${libcore}
        ${libinternet}
        ${libpoint-to-point}
        ${libflow-monitor}
        ${libapplications}
        ${libtraffic-control}
  )
  endif()
endforeach()
