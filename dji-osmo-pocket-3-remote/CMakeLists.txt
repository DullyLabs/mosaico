cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(COMPILE_DEFINITIONS LV_CONF_PATH="${CMAKE_SOURCE_DIR}/../common/lv_conf.h" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS LV_USE_IMAGE=1 APPEND)
project(pocket3_rc)

# Preserve managed/SDK sources. Scope the minimum-delay adapter to BMI270 only.
idf_component_get_property(bmi_lib espressif__bmi270 COMPONENT_LIB)
idf_component_get_property(bmi_dir espressif__bmi270 COMPONENT_DIR)
set_property(SOURCE "${bmi_dir}/src/bmi270.c" TARGET_DIRECTORY ${bmi_lib}
    APPEND PROPERTY COMPILE_OPTIONS "-include" "${CMAKE_CURRENT_SOURCE_DIR}/main/oft_bmi_delay.h" "-DOFT_BMI_DELAY_OVERRIDE=1")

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
