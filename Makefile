# Voyager-RK200 — Yamaha SU200 Windows 11 Standalone Sampler Emulator
# Build system for Blender 4.0 3D UI pipeline + Native Linux DSP Tests + Windows 11 x64 .exe

WIN_CXX     := x86_64-w64-mingw32-g++-posix
WIN_WINDRES := x86_64-w64-mingw32-windres
HOST_CXX    := g++

BUILD_DIR   := build
TARGET_EXE  := $(BUILD_DIR)/Voyager-RK200.exe
RES_OBJ     := $(BUILD_DIR)/resources.o
TEST_BIN    := $(BUILD_DIR)/test_su200_dsp

WIN_CXXFLAGS := -O2 -std=c++20 -Wall -Wextra -Isrc -municode -mwindows
WIN_LDFLAGS  := -static-libgcc -static-libstdc++ -Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic \
                -lgdiplus -lole32 -lcomdlg32 -lshell32 -lshlwapi -lwinmm -lavrt -luser32 -lgdi32 -ladvapi32 -lmsimg32

ASSETS := assets/ui_base.png assets/ui_lit.png assets/ui_pressed.png assets/knob_strip.png

.PHONY: all assets textures win64 test clean

all: test win64

textures:
	python3 blender/generate_panel_tex.py

assets: textures
	blender --background --python blender/build_su200_blender.py
	python3 blender/post_grade.py

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(RES_OBJ): src/resources.rc src/resource_ids.h $(ASSETS) | $(BUILD_DIR)
	$(WIN_WINDRES) -Isrc src/resources.rc -O coff -o $(RES_OBJ)

win64: $(TARGET_EXE)

$(TARGET_EXE): src/main_win32.cpp src/su200_types.h src/su200_adpcm.h src/su200_dsp.h \
               src/su200_engine.h src/su200_lcd.h src/win_audio.h src/win_asio.h src/win_midi.h \
               src/layout_coords.h $(RES_OBJ) | $(BUILD_DIR)
	$(WIN_CXX) $(WIN_CXXFLAGS) src/main_win32.cpp $(RES_OBJ) -o $(TARGET_EXE) $(WIN_LDFLAGS)
	@echo "Built standalone Windows 11 executable: $(TARGET_EXE)"
	@ls -lh $(TARGET_EXE)

test: | $(BUILD_DIR)
	$(HOST_CXX) -O2 -std=c++20 -Wall -Wextra -Isrc tests/test_dsp.cpp -o $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(BUILD_DIR)
