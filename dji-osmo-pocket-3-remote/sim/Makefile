# make: the screens and the protocol tests.
.PHONY: all
all: build/sim build/protocol
LVGL_FLAGS = -DLV_USE_IMAGE=1
include ../../common/sim/lvgl.mk
P = ../components/oft_protocol
CFLAGS += -Ishim -I../main -I$(P)/include
UI = sim.c ../main/ui.c ../../common/apps.c ../../common/battery.c ../../common/parts.c ../../common/fonts/bolt24.c ../../common/fonts/icons32.c ../../common/fonts/icons40.c ../../common/fonts/text24.c ../../common/fonts/text30.c ../../common/fonts/text44.c $(P)/oft_settings.c $(P)/oft_interval.c $(P)/oft_duml.c

build/sim: $(UI) $(HEADERS) $(wildcard ../main/*.h) build/liblvgl.a
	$(CC) $(CFLAGS) $(UI) build/liblvgl.a -lz -lm -o $@
build/protocol: $(wildcard $(P)/*.c $(P)/include/*.h $(P)/test/*.c shim/*.h)
	mkdir -p build && printf '#include <setjmp.h>\nint unity_tests, unity_failures;\njmp_buf unity_end;\n' > build/unity.c
	$(CC) $(CFLAGS) $(P)/*.c $(P)/test/*.c build/unity.c -lm -o $@
