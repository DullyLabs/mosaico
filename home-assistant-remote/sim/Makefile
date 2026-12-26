# make: the simulator.
.PHONY: sim
sim: build/sim
include ../../common/sim/lvgl.mk
APP = $(wildcard ../app/*.c) fake_ha.c sim.c $(COMMON)

build/sim: $(APP) $(HEADERS) $(wildcard ../app/*.h *.h) ../home_config.example.h build/liblvgl.a
	$(CC) $(CFLAGS) -I../app '-DHOME_CONFIG="../home_config.example.h"' $(APP) build/liblvgl.a -lz -lm -o $@
