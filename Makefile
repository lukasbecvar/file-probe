TARGET      ?= file-probe
VERSION     ?= 2.0.0
CXX         ?= g++
PKG_CONFIG  ?= pkg-config
BUILD_DIR   ?= build
SRC_DIR     := src
TEST_DIR    := tests
PREFIX      ?= /usr/local
BINDIR      ?= $(PREFIX)/bin
DESTDIR     ?=
NO_FFMPEG   ?= 0

CXXFLAGS ?= -O2
override CXXFLAGS += -std=c++17 -Wall -Wextra -Wpedantic -Iinclude -DFILE_PROBE_VERSION=\"$(VERSION)\"
DEPFLAGS ?= -MMD -MP

ifeq ($(NO_FFMPEG),1)
override CXXFLAGS += -DFILE_PROBE_NO_FFMPEG
FFMPEG_LIBS :=
else
FFMPEG_CFLAGS := $(shell $(PKG_CONFIG) --cflags libavformat libavcodec libavutil 2>/dev/null)
FFMPEG_LIBS   := $(shell $(PKG_CONFIG) --libs libavformat libavcodec libavutil 2>/dev/null)
ifeq ($(strip $(FFMPEG_LIBS)),)
FFMPEG_LIBS = -lavformat -lavcodec -lavutil
endif
override CXXFLAGS += $(FFMPEG_CFLAGS)
endif

LDLIBS := $(FFMPEG_LIBS) -lm

SOURCES      := $(wildcard $(SRC_DIR)/*.cpp)
OBJECTS      := $(patsubst $(SRC_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(SOURCES))
LIB_OBJECTS  := $(filter-out $(BUILD_DIR)/main.o,$(OBJECTS))
TEST_SOURCES := $(wildcard $(TEST_DIR)/*.cpp)
TEST_OBJECTS := $(patsubst $(TEST_DIR)/%.cpp,$(BUILD_DIR)/tests/%.o,$(TEST_SOURCES))
TEST_BINARY  := $(BUILD_DIR)/file-probe-tests
DEPFILES     := $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d)

.PHONY: all clean install uninstall test debug

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD_DIR)/tests/%.o: $(TEST_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

$(TEST_BINARY): $(LIB_OBJECTS) $(TEST_OBJECTS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $^ -o $@ $(LDLIBS)

test: $(TEST_BINARY) $(TARGET)
	./$(TEST_BINARY)

# Debug build with sanitizers: make debug BUILD_DIR=build-debug
debug:
	$(MAKE) BUILD_DIR=build-debug CXXFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
		LDFLAGS="-fsanitize=address,undefined" TARGET=file-probe-debug

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET)

clean:
	rm -rf $(BUILD_DIR) build-debug $(TARGET) file-probe-debug

-include $(DEPFILES)
