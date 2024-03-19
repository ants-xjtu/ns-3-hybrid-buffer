set (source_files
    helper/switch-mmu-helper.cc
    model/buffer-pool.cc
    model/contiguous-buffer-pool.cc
    model/off-chip-buffer.cc
    model/switch-mmu.cc
    utils/net-device-queue-interface.cc
)

set (header_files
    helper/switch-mmu-helper.h
    model/switch-mmu.h
    model/off-chip-buffer.h
    model/buffer-pool.h
    model/contiguous-buffer-pool.h
    utils/net-device-queue-interface.h
)

build_lib(
    LIBNAME switch
    SOURCE_FILES ${source_files}
    HEADER_FILES ${header_files}
    LIBRARIES_TO_LINK ${libcore}
                      ${libnetwork}
    TEST_SOURCES 
        test/switch-mmu-test-suite.cc
)

