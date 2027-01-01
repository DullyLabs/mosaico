# make: the remote's screens as WebAssembly (needs emscripten) and the two 3D models (needs uv).
.PHONY: all
all: site/remote.wasm.js site/models.glb
CC = emcc
AR = emar
LVGL_FLAGS = -DLV_USE_IMAGE=1
include ../../common/sim/lvgl.mk
P = ../components/oft_protocol
CFLAGS += -Ishim -I../sim/shim -I../main -I$(P)/include
SRC = remote.c ../main/ui.c ../../common/battery.c ../../common/parts.c $(addprefix ../../common/fonts/,bolt24.c icons32.c icons40.c text24.c text30.c text44.c) $(addprefix $(P)/,oft_settings.c oft_interval.c oft_duml.c oft_capture.c)
LINK = -sMODULARIZE -sEXPORT_ES6 -sEXPORT_NAME=Remote -sSINGLE_FILE -sENVIRONMENT=web -sEXPORTED_RUNTIME_METHODS=HEAPU16 -sINITIAL_MEMORY=33554432

site/remote.wasm.js: $(SRC) $(HEADERS) $(wildcard shim/*.h) build/liblvgl.a
	$(CC) $(CFLAGS) $(SRC) build/liblvgl.a -lm $(LINK) -o $@
site/models.glb: models.py
	uv run --script models.py $@
