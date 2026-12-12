cmake_minimum_required(VERSION 3.22)
# Optional source cross-check. Keep the upstream header outside tracked source.
if(NOT IS_ABSOLUTE "${BUILD}" OR NOT EXISTS "${HEADER}")
    message(FATAL_ERROR "Pass absolute BUILD and the downloaded KOReader HEADER")
endif()
file(READ "${CMAKE_CURRENT_LIST_DIR}/fixtures/koreader-mtk-abi.json" fixture)
string(JSON expected_hash GET "${fixture}" sha256)
file(SHA256 "${HEADER}" actual_hash)
if(NOT actual_hash STREQUAL expected_hash)
    message(FATAL_ERROR "KOReader header differs from the pinned ABI fixture")
endif()
file(READ "${HEADER}" declarations)
string(FIND "${declarations}" "[[" start)
if(start LESS 0)
    message(FATAL_ERROR "Missing FFI declaration block")
endif()
math(EXPR start "${start} + 2")
string(SUBSTRING "${declarations}" ${start} -1 declarations)
string(REGEX REPLACE "\\]\\][ \r\n]*$" "" declarations "${declarations}")
set(checks "")
foreach(pair "send_update;MXCFB_SEND_UPDATE_MTK" "wait_complete;MXCFB_WAIT_FOR_UPDATE_COMPLETE"
        "update_bytes;sizeof(struct mxcfb_update_data_mtk)"
        "completion_bytes;sizeof(struct mxcfb_update_marker_data)"
        "gcc16;MTK_WAVEFORM_MODE_GCC16" "glrc16;MTK_WAVEFORM_MODE_GLRC16"
        "gc16;MTK_WAVEFORM_MODE_GC16" "auto;WAVEFORM_MODE_AUTO" "ambient;TEMP_USE_AMBIENT"
        "swipe_up;MTK_SWIPE_UP" "swipe_down;MTK_SWIPE_DOWN"
        "swipe_flag;MTK_EPDC_FLAG_ENABLE_SWIPE" "swipe_left;MTK_SWIPE_LEFT" "swipe_right;MTK_SWIPE_RIGHT")
    list(GET pair 0 key)
    list(GET pair 1 expression)
    string(JSON expected GET "${fixture}" "${key}")
    string(APPEND checks "if ((${expression}) != ${expected}ULL) { puts(\"ABI mismatch: ${key}\"); return 1; }\n")
endforeach()
foreach(pair "send_update;MXCFB_SEND_UPDATE_ZELDA" "update_bytes;sizeof(struct mxcfb_update_data_zelda)")
    list(GET pair 0 key)
    list(GET pair 1 expression)
    string(JSON expected GET "${fixture}" zelda "${key}")
    string(APPEND checks "if ((${expression}) != ${expected}ULL) { puts(\"Zelda ABI mismatch: ${key}\"); return 1; }\n")
endforeach()
foreach(pair "region;update_region" "waveform;waveform_mode" "mode;update_mode" "marker;update_marker"
        "temperature;temp" "flags;flags" "dither;dither_mode" "quantization;quant_bit"
        "alternateAddress;alt_buffer_data.phys_addr" "alternateWidth;alt_buffer_data.width"
        "alternateHeight;alt_buffer_data.height" "alternateRegion;alt_buffer_data.alt_update_region"
        "swipeDirection;swipe_data.direction" "swipeSteps;swipe_data.steps"
        "histogramBlackWhite;hist_bw_waveform_mode" "histogramGray;hist_gray_waveform_mode"
        "timestampPxp;ts_pxp" "timestampEpdc;ts_epdc")
    list(GET pair 0 key)
    list(GET pair 1 member)
    string(JSON expected GET "${fixture}" offsets "${key}")
    string(APPEND checks "if (offsetof(struct mxcfb_update_data_mtk, ${member}) != ${expected}) { puts(\"ABI mismatch: ${key}\"); return 1; }\n")
    if(NOT key MATCHES "^swipe")
        string(JSON expected GET "${fixture}" zelda offsets "${key}")
        string(APPEND checks "if (offsetof(struct mxcfb_update_data_zelda, ${member}) != ${expected}) { puts(\"Zelda ABI mismatch: ${key}\"); return 1; }\n")
    endif()
endforeach()
foreach(pair "MXCFB_SEND_UPDATE;1078478382" "sizeof(struct mxcfb_update_data);72"
        "offsetof(struct mxcfb_update_data, hist_bw_waveform_mode);28"
        "offsetof(struct mxcfb_update_data, hist_gray_waveform_mode);32"
        "offsetof(struct mxcfb_update_data, temp);36" "offsetof(struct mxcfb_update_data, alt_buffer_data);44")
    list(GET pair 0 expression)
    list(GET pair 1 expected)
    string(APPEND checks "if ((${expression}) != ${expected}) { puts(\"Wario ABI mismatch: ${expression}\"); return 1; }\n")
endforeach()
file(MAKE_DIRECTORY "${BUILD}")
file(WRITE "${BUILD}/compare.c" "#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n${declarations}\nint main(void) {\n${checks}\nprintf(\"KOReader declaration sizes: legacy=%zu Rex=%zu Zelda=%zu MTK=%zu\\n\", sizeof(struct mxcfb_update_data), sizeof(struct mxcfb_update_data_rex), sizeof(struct mxcfb_update_data_zelda), sizeof(struct mxcfb_update_data_mtk));\nreturn 0;\n}\n")
find_program(compiler NAMES cc clang gcc REQUIRED)
execute_process(COMMAND "${compiler}" -std=c11 "${BUILD}/compare.c" -o "${BUILD}/compare"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BUILD}/compare" COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Pinned KOReader declarations agree with the MediaTek, Zelda and Wario fixtures")
