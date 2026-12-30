# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

PREFIX ?= /usr/local
BUILD ?= build
PACKAGES = sdl3 epoxy openxr x11
CFLAGS ?= -O2 -g
VERSION ?= $(shell cat ../VERSION)
ALL_CFLAGS = -std=gnu17 -Wall -Wextra -MMD -MP $(shell pkg-config --cflags $(PACKAGES)) $(CFLAGS)
LIBS = $(shell pkg-config --libs $(PACKAGES)) -lm -ldl
OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(wildcard *.c))

$(BUILD)/wrf: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(BUILD)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

$(BUILD)/main.o: ALL_CFLAGS += -DWRF_VERSION='"$(VERSION)"'

$(BUILD)/unit: ../tests/unit.c $(filter-out $(BUILD)/main.o,$(OBJECTS))
	$(CC) $(ALL_CFLAGS) -I. $(LDFLAGS) -o $@ $^ $(LIBS)

check: $(BUILD)/unit
	$<

install: $(BUILD)/wrf
	install -Dm755 $< $(PREFIX)/bin/wrf

clean:
	rm -rf $(BUILD)

all: $(BUILD)/wrf

.PHONY: all check install clean
-include $(OBJECTS:.o=.d)
