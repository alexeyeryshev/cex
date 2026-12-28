# Builds build/Cex.app. Run `make -j`. Requires only the Xcode command line tools.
CXX      := xcrun clang++
ENGINE   := third_party/transcribe
APP      := build/Cex.app/Contents
CXXFLAGS := -std=c++26 -O3 -flto -mcpu=apple-m1 -mmacosx-version-min=15.0 -fvisibility=hidden -Wall -Wextra -Wshadow -Werror -MMD -MP
LDFLAGS  := -flto -O3 -mcpu=apple-m1 -mmacosx-version-min=15.0 -Wl,-dead_strip -Wl,-dead_strip_dylibs -Wl,-x
# The command line needs CoreFoundation only for text that is not ASCII, so it loads on first use.
CLI_LIBS := -Wl,-delay_framework,CoreFoundation
# The app finds the AppKit classes by name, so the linker must keep a framework that looks unused.
APP_LIBS := -Wl,-needed_framework,AppKit -framework ApplicationServices -framework AudioToolbox -framework CoreFoundation
ENG_LIBS := -L$(ENGINE)/lib -ltranscribe -lggml -lggml-cpu -lggml-metal -lggml-base \
            -framework Metal -framework Foundation -framework CoreFoundation -framework Accelerate -framework AudioToolbox

SHARED_OBJ := build/obj/history.o build/obj/paths.o
CLI_OBJ    := build/obj/main.o $(SHARED_OBJ)
APP_OBJ    := build/obj/app.o $(SHARED_OBJ)
ENG_OBJ    := $(patsubst src/%.cpp,build/obj/%.o,$(wildcard src/engine/*.cpp))

app: $(APP)/_CodeSignature/CodeResources

$(ENGINE)/.sha256:
	./scripts/fetch-engine.sh

build/obj/%.o: src/%.cpp | $(ENGINE)/.sha256
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -isystem $(ENGINE)/include -c $< -o $@

$(APP)/MacOS/cex: $(CLI_OBJ)
	@mkdir -p $(@D)
	$(CXX) $(LDFLAGS) $^ $(CLI_LIBS) -o $@

$(APP)/MacOS/cex-app: $(APP_OBJ)
	@mkdir -p $(@D)
	$(CXX) $(LDFLAGS) $^ $(APP_LIBS) -o $@

$(APP)/Frameworks/libcexengine.dylib: $(ENG_OBJ)
	@mkdir -p $(@D)
	$(CXX) $(LDFLAGS) -dynamiclib -install_name @rpath/libcexengine.dylib -Wl,-exported_symbol,'_cex_engine_*' $^ $(ENG_LIBS) -o $@

$(APP)/_CodeSignature/CodeResources: $(APP)/MacOS/cex $(APP)/MacOS/cex-app $(APP)/Frameworks/libcexengine.dylib resources/Info.plist THIRD_PARTY_NOTICES.md
	@mkdir -p $(APP)/Resources
	cp resources/Info.plist $(APP)/Info.plist
	cp $(ENGINE)/metallib/*.metallib THIRD_PARTY_NOTICES.md $(APP)/Resources/
	codesign --force --sign - $(APP)/Frameworks/libcexengine.dylib $(APP)/MacOS/cex
	codesign --force --sign - build/Cex.app

# `make test` runs the unit tests with the address, undefined-behavior, and thread sanitizers.
TEST_SRC   := tests/unit.cpp src/history.cpp src/engine/mel.cpp src/engine/audio_file.cpp
TEST_FLAGS := -std=c++26 -O1 -g -mcpu=apple-m1 -mmacosx-version-min=15.0 -Wall -Wextra -Wshadow -Werror \
              -framework Accelerate -framework AudioToolbox -framework CoreFoundation
build/test/unit-asan: SAN := address,undefined -fno-sanitize-recover=all
build/test/unit-tsan: SAN := thread
build/test/unit-%: $(TEST_SRC) $(wildcard src/*.hpp src/engine/*.hpp) Makefile
	@mkdir -p $(@D)
	$(CXX) $(TEST_FLAGS) -fsanitize=$(SAN) $(TEST_SRC) -o $@
run-asan run-tsan: run-%: build/test/unit-%
	$<
test: run-asan run-tsan

# A tool for `tests/accuracy.py`. It needs the metallib files next to it.
build/test/batch: tests/batch.cpp src/json.hpp $(ENG_OBJ)
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $< $(ENG_OBJ) $(ENG_LIBS) -o $@
	cp $(ENGINE)/metallib/*.metallib $(@D)

clean:
	rm -rf build

.PHONY: app clean test run-asan run-tsan
-include $(wildcard build/obj/*.d build/obj/engine/*.d)
