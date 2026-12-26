# Cisco's source at the commit its v2.6.0 tag names, with psram.patch: as it comes, it needs more memory and time than the board has.
set(vendor "${CMAKE_CURRENT_LIST_DIR}/vendor")
if(NOT EXISTS "${vendor}/codec")
    execute_process(COMMAND git clone -q --depth 1 -b v2.6.0 https://github.com/cisco/openh264.git "${vendor}" COMMAND_ERROR_IS_FATAL ANY)
endif()
execute_process(COMMAND git -C "${vendor}" rev-parse HEAD OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT commit STREQUAL "652bdb7719f30b52b08e506645a7322ff1b2cc6f")
    message(FATAL_ERROR "OpenH264 is not v2.6.0: ${commit}")
endif()
set(patch "${CMAKE_CURRENT_LIST_DIR}/psram.patch")
execute_process(COMMAND git -C "${vendor}" apply --reverse --check "${patch}" RESULT_VARIABLE unpatched ERROR_QUIET)
if(unpatched)
    execute_process(COMMAND git -C "${vendor}" checkout -q -- . COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${vendor}" apply "${patch}" COMMAND_ERROR_IS_FATAL ANY)
endif()
file(GLOB common "vendor/codec/common/src/*.cpp")
file(GLOB decoder "vendor/codec/decoder/core/src/*.cpp" "vendor/codec/decoder/plus/src/*.cpp")
idf_component_register(SRCS ${common} ${decoder} "compat/length_bridge.cpp" "compat/psram_alloc.cpp" "compat/quarter.cpp"
    INCLUDE_DIRS "vendor/codec/api" "compat" PRIV_INCLUDE_DIRS "vendor/codec/common/inc"
    "vendor/codec/decoder/core/inc" "vendor/codec/decoder/plus/inc" "vendor/codec/api/wels"
    REQUIRES pthread heap)
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/vendor/codec/common/src/memory_align.cpp"
    PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/compat/psram_alloc.h")
# Upstream C/C++ fallback only; no x86/ARM assembly or encoder.
target_compile_definitions(${COMPONENT_LIB} PRIVATE NDEBUG GENERATED_VERSION_HEADER)
target_compile_options(${COMPONENT_LIB} PRIVATE -Os -fno-strict-aliasing -std=gnu++11 -Wno-error
    -include "${CMAKE_CURRENT_SOURCE_DIR}/compat/oft_posix.h")
# Keep -O3 only on hot pixel/entropy decoding loops so code stays compact and fits I-cache.
foreach(hot
    "compat/quarter.cpp"
    "vendor/codec/common/src/deblocking_common.cpp"
    "vendor/codec/common/src/intra_pred_common.cpp"
    "vendor/codec/common/src/mc.cpp"
    "vendor/codec/decoder/core/src/bit_stream.cpp"
    "vendor/codec/decoder/core/src/cabac_decoder.cpp"
    "vendor/codec/decoder/core/src/deblocking.cpp"
    "vendor/codec/decoder/core/src/decode_mb_aux.cpp"
    "vendor/codec/decoder/core/src/decode_slice.cpp"
    "vendor/codec/decoder/core/src/get_intra_predictor.cpp"
    "vendor/codec/decoder/core/src/parse_mb_syn_cabac.cpp"
    "vendor/codec/decoder/core/src/parse_mb_syn_cavlc.cpp"
    "vendor/codec/decoder/core/src/rec_mb.cpp")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/${hot}" PROPERTIES COMPILE_OPTIONS "-O3")
endforeach()
