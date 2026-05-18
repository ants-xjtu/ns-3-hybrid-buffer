# Get all files in dir.
file(GLOB test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/[^.]*.cc)

#Return early if no sources in the dir.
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
        ../helper/sim-helper.cc
        ../helper/cdf.cc
        ../helper/multi-node-base.cc
        ../helper/leaf-spine-sim-helper.cc
        ../helper/topology-config.cc
        ../helper/topology-leaf-spine-config.cc
        ../applications/ai-workload-scenario.cc
        ../applications/ai-workload-generator.cc
        ../applications/ai-workload-helper.cc
        ../applications/ai-workload-scheduler.cc
        ../applications/ai-workload-tracker.cc
        # ../applications/fullmesh-application.cc
        # ../applications/fullmesh-helper.cc
    HEADER_FILES
        ../helper/sim-helper.h
        ../helper/cdf.h
        ../helper/multi-node-base.h
        ../helper/leaf-spine-sim-helper.h
        ../helper/topology-config.h
        ../applications/ai-workload-scenario.h
        ../applications/ai-workload-generator.h
        ../applications/ai-workload-helper.h
        ../applications/ai-workload-scheduler.h
        ../applications/ai-workload-tracker.h
        # ../applications/fullmesh-application.h
        # ../applications/fullmesh-helper.h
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
