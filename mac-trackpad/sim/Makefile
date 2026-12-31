.PHONY: sim
sim: build/sim
include ../../common/sim/lvgl.mk
UI = sim.c ../main/ui.c ../main/pad.c $(COMMON)

build/sim: $(UI) $(HEADERS) $(wildcard ../main/*.h) build/liblvgl.a
	$(CC) $(CFLAGS) $(UI) build/liblvgl.a -lz -lm -o $@
