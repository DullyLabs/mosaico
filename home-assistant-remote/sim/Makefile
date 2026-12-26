# make: the simulator.
.PHONY: sim
sim: build/sim
LVGL_FLAGS = -DLV_USE_BUTTONMATRIX=1 -DLV_USE_KEYBOARD=1 -DLV_USE_TEXTAREA=1 -DLV_GRADIENT_MAX_STOPS=7 -DLV_DRAW_SW_SUPPORT_RGB888=1
include ../../common/sim/lvgl.mk
APP = $(wildcard ../app/*.c) fake_ha.c sim.c $(COMMON)

build/sim: $(APP) $(HEADERS) $(wildcard ../app/*.h *.h) ../home_config.example.h build/liblvgl.a
	$(CC) $(CFLAGS) -I../app '-DHOME_CONFIG="../home_config.example.h"' $(APP) build/liblvgl.a -lz -lm -o $@
