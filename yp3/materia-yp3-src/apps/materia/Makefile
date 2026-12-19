CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra -Wpedantic
CPPFLAGS += -Iinclude
BUILD := build
CORE_SRC := src/fb.c src/font.c src/player.c src/album_art.c src/sprite.c src/dsp.c src/app.c src/input.c
CORE_OBJ := $(CORE_SRC:src/%.c=$(BUILD)/%.o)

UNAME_S := $(shell uname -s 2>/dev/null)
ifeq ($(UNAME_S),Linux)
GUI_LIBS := -lX11
# Album-art decoding is optional on Linux: use libjpeg/libpng when the
# development headers are present, otherwise fall back to default art.
ifeq ($(shell test -f /usr/include/jpeglib.h && echo yes),yes)
CPPFLAGS += -DYP3_HAVE_LIBJPEG=1
GUI_LIBS += -ljpeg
endif
ifeq ($(shell test -f /usr/include/png.h && echo yes),yes)
CPPFLAGS += -DYP3_HAVE_LIBPNG=1
GUI_LIBS += -lpng
endif
else
GUI_LIBS :=
endif

.PHONY: all test screenshots clean
all: $(BUILD)/yp3ff7-sim

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c include/yp3ff7.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/yp3ff7-sim: $(CORE_OBJ) $(BUILD)/main_sim.o
	$(CC) $(CFLAGS) $^ -o $@ $(GUI_LIBS)

$(BUILD)/yp3ff7-tests: $(CORE_OBJ) tests/test_core.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@ $(GUI_LIBS)

test: $(BUILD)/yp3ff7-tests $(BUILD)/yp3ff7-sim
	./$(BUILD)/yp3ff7-tests
	./$(BUILD)/yp3ff7-sim --headless --screen now --playing --position-ms 4200 --tick-ms 500 --screenshot $(BUILD)/headless-check.bmp --scale 2

screenshots: $(BUILD)/yp3ff7-sim
	mkdir -p screenshots
	./$(BUILD)/yp3ff7-sim --headless --screen menu --playing --tick-ms 700 --screenshot screenshots/menu.bmp --scale 3
	./$(BUILD)/yp3ff7-sim --headless --screen now --playing --position-ms 4200 --tick-ms 700 --screenshot screenshots/now-playing.bmp --scale 3
	./$(BUILD)/yp3ff7-sim --headless --screen music --playing --tick-ms 300 --screenshot screenshots/music.bmp --scale 3
	./$(BUILD)/yp3ff7-sim --headless --screen idle --playing --tick-ms 1600 --screenshot screenshots/idle.bmp --scale 3

clean:
	rm -rf $(BUILD)
