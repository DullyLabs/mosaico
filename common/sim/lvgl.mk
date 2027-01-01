# Fetches LVGL, the release Espressif's own board package pins, and builds it for one app's simulator with its $(LVGL_FLAGS).
LVGL = ../../common/sim/build/lvgl
CFLAGS = -std=gnu17 -O2 -Wall -Wno-unused-parameter -Wno-format-zero-length -I../../common -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE $(LVGL_FLAGS)
COMMON = ../../common/apps.c ../../common/battery.c ../../common/parts.c $(wildcard ../../common/fonts/*.c)
HEADERS = $(wildcard ../../common/*.h ../../common/*/*.h)

build/liblvgl.a: ../../common/lv_conf.h | $(LVGL)
	rm -rf build/o && mkdir -p build/o && cd build/o && find ../../$(LVGL)/src -name '*.c' | xargs -P 8 -n 24 $(CC) -std=gnu17 -O2 -w -I../../../../common -I../../$(LVGL) -DLV_CONF_INCLUDE_SIMPLE $(LVGL_FLAGS) -c && $(AR) rcs ../liblvgl.a *.o
$(LVGL):
	mkdir -p $(dir $@) && git clone -q --depth 1 -b v9.5.0 https://github.com/lvgl/lvgl.git $@
