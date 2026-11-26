# Desktop simulator build (macOS, AppKit). Usage: ./sim   or   make sim
# PlatformIO handles the ESP32 firmware and native tests (see platformio.ini).

BUILD   := build/sim
TARGET  := $(BUILD)/subway_sim

DEFS    := -DSUBWAY_SIM -DLV_CONF_INCLUDE_SIMPLE
INCS    := -Iinclude -Isrc -Ilib/lvgl -Ilib/ArduinoJson/src
CFLAGS  := -O2 -g $(DEFS) $(INCS) -MMD -MP -w
CXXFLAGS:= -std=c++17 -O1 -g -Wall -Wno-unused-function $(DEFS) $(INCS) -MMD -MP
OBJCXXFLAGS := $(CXXFLAGS) -fobjc-arc
LDFLAGS := -framework Cocoa -framework Foundation -framework ImageIO

LVGL_SRC := $(shell find lib/lvgl/src -name '*.c')
APP_SRC  := $(wildcard src/app/*.cpp src/gtfs/*.cpp src/flights/*.cpp src/weather/*.cpp src/stations/*.cpp src/web/*.cpp src/ui/*.cpp) \
            $(wildcard src/platform/desktop/*.cpp) src/main_desktop.cpp
MM_SRC   := $(wildcard src/platform/desktop/*.mm)

OBJS := $(LVGL_SRC:%.c=$(BUILD)/%.o) $(APP_SRC:%.cpp=$(BUILD)/%.o) $(MM_SRC:%.mm=$(BUILD)/%.o)

.PHONY: sim clean
sim: $(TARGET)

$(TARGET): $(OBJS)
	@echo "  LINK  $@"
	@$(CXX) $(OBJS) $(LDFLAGS) -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: %.mm
	@mkdir -p $(dir $@)
	@echo "  OBJC  $<"
	@$(CXX) $(OBJCXXFLAGS) -c $< -o $@

clean:
	rm -rf build

-include $(OBJS:.o=.d)
