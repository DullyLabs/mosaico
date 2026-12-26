cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(COMPILE_DEFINITIONS LV_CONF_PATH="${CMAKE_SOURCE_DIR}/../common/lv_conf.h" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_USE_BUTTONMATRIX=1 APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_USE_KEYBOARD=1 APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_USE_TEXTAREA=1 APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_GRADIENT_MAX_STOPS=7 APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_DRAW_SW_SUPPORT_RGB888=1 APPEND)
project(home_rc)

idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
idf_component_get_property(lvgl_dir lvgl__lvgl COMPONENT_DIR)
foreach(hot
    "src/draw/sw/blend/lv_draw_sw_blend_to_rgb565.c"
    "src/draw/sw/blend/lv_draw_sw_blend_to_rgb565_swapped.c"
    "src/draw/sw/lv_draw_sw_fill.c"
    "src/draw/sw/lv_draw_sw_letter.c"
    "src/draw/sw/lv_draw_sw_mask.c"
    "src/font/fmt_txt/lv_font_fmt_txt.c")
    set_property(SOURCE "${lvgl_dir}/${hot}" TARGET_DIRECTORY ${lvgl_lib} APPEND PROPERTY COMPILE_OPTIONS "-O3")
endforeach()
