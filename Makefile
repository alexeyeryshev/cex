# Builds build/Cex.app. Requires only the Xcode command line tools.
#
#   make -j8             The app, optimized for release. A `-j` without a number starts all compilers at the same time.
#   make -j8 DEV=1       The app without link-time optimization, in build/dev. Fast to build again.
#   make -j8 test        All unit tests, with the address and undefined-behavior sanitizers.
#   make test-text       The tests of one module: tests/unit/text.cpp. ONLY="part of a name" runs some of them.
#   make test-app        The tests of the complete app: tests/app.py.
#   make check-text      Compiles one module and the modules that it uses.
#   make dmg SIGN="..."   The disk image of a release: scripts/make-dmg.sh.
#   V=1 prints the commands.
CXX     := xcrun clang++
ENGINE  := third_party/transcribe
OUT     ?= build$(if $(DEV),/dev)
APP     := $(OUT)/Cex.app/Contents
comma   := ,
Q       := $(if $(V),,@)
# The certificate for the signature. macOS asks for the permissions again after each build with the ad-hoc signature "-".
SIGN    ?= -

TARGET   := -mcpu=apple-m1 -mmacosx-version-min=15.0
COMMON   := -std=c++26 $(TARGET) -Wall -Wextra -Wshadow -Werror -MMD -MP -I src -isystem $(ENGINE)/include
CXXFLAGS := $(COMMON) $(if $(DEV),-O1 -g,-O3 -flto) -fvisibility=hidden -fvisibility-inlines-hidden
LDFLAGS  := $(TARGET) -Wl,-dead_strip -Wl,-dead_strip_dylibs $(if $(DEV),,-flto -O3 -Wl,-x)

# Each module is a static library, so a program contains only the parts that it uses.
include src/modules.mk
MODULES := $(patsubst src/%/,%,$(wildcard src/*/))
all_deps = $(sort $1 $(foreach d,$(DEPS_$1),$(call all_deps,$d)))
sources  = $(wildcard src/$1/*.cpp src/$1/*.mm)
objects  = $(patsubst src/%,$2/%.o,$(call sources,$1))
archives = $(foreach m,$(call all_deps,$1),$(if $(call sources,$m),$2/lib$m.a))
libs     = $(sort $(filter-out -framework,$(filter -l% -L%,$(foreach m,$(call all_deps,$1),$(LIBS_$m))))) \
           $(addprefix -framework ,$(sort $(filter-out -%,$(foreach m,$(call all_deps,$1),$(LIBS_$m)))))
# Links the objects of module $1 and the needed parts of the modules that it uses.
link     = $(LDFLAGS) -Wl,-force_load,$2/lib$1.a $(filter-out $2/lib$1.a,$(call archives,$1,$2)) $(call libs,$1)

app: $(APP)/_CodeSignature/CodeResources

$(ENGINE)/.sha256:
	./scripts/fetch-engine.sh

# $1: module, $2: folder of the objects, $3: flags.
define module_rules
$2/lib$1.a: $(call objects,$1,$2)
	@rm -f $$@
	@xcrun libtool -static -no_warning_for_no_symbols -o $$@ $$^
$2/$1/%.cpp.o: src/$1/%.cpp Makefile src/modules.mk | $(ENGINE)/.sha256
	@mkdir -p $$(@D)
	$(if $(V),,@echo "  $$<")
	$(Q)$(CXX) $3 -c $$< -o $$@
$2/$1/%.mm.o: src/$1/%.mm Makefile src/modules.mk | $(ENGINE)/.sha256
	@mkdir -p $$(@D)
	$(if $(V),,@echo "  $$<")
	$(Q)$(CXX) $3 -fobjc-arc -c $$< -o $$@
endef
OBJ := $(OUT)/obj
$(foreach m,$(MODULES),$(eval $(call module_rules,$m,$(OBJ),$(CXXFLAGS))))
check-%: ; @$(MAKE) --no-print-directory $(call archives,$*,$(OBJ))

# `cex` starts in 2 ms, so it has few libraries. `cex-tools` has the commands that need more. The libraries of macOS that are
# in the list start on first use.
delayed = $(addprefix -Wl$(comma)-delay_framework$(comma),$1)
$(APP)/MacOS/cex: $(call archives,cli,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(call link,cli,$(OBJ)) $(call delayed,CoreFoundation) -o $@
$(APP)/MacOS/cex-tools: $(call archives,tools,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(call link,tools,$(OBJ)) $(call delayed,Accelerate AudioToolbox CoreFoundation CoreServices Foundation JavaScriptCore) -Wl,-delay-lsqlite3 -o $@
$(APP)/MacOS/cex-app: $(call archives,app,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(call link,app,$(OBJ)) -fobjc-arc -o $@
$(APP)/Frameworks/libcexengine.dylib: $(call archives,engine,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(call link,engine,$(OBJ)) -dynamiclib -install_name @rpath/libcexengine.dylib -Wl,-exported_symbol,_cex_engine_library -o $@

# This file changes only if SIGN changes. Then the app gets a new signature.
$(OUT)/signer: FORCE
	@mkdir -p $(@D)
	@echo "$(SIGN)" | cmp -s - $@ || echo "$(SIGN)" > $@
FORCE:
# A release needs a "Developer ID" certificate, the hardened runtime, and the time of a server. The hardened runtime loads a
# library only if it has the same Apple team as the app, and other certificates can be without a team.
RELEASE = $(if $(findstring Developer ID,$(SIGN)),--options runtime --timestamp)
# `codesign` writes a line for each signature that it replaces. So its words are only of interest after an error.
sign = words=$$(codesign --force --sign "$(SIGN)" $(RELEASE) $1 2>&1) || { echo "$$words" >&2; exit 1; }

RESOURCES := $(shell find resources -type f -not -name Info.plist -not -name '.*' 2>/dev/null)
$(APP)/_CodeSignature/CodeResources: $(APP)/MacOS/cex $(APP)/MacOS/cex-tools $(APP)/MacOS/cex-app $(APP)/Frameworks/libcexengine.dylib resources/Info.plist $(RESOURCES) LICENSE THIRD_PARTY_NOTICES.md scripts/cex.entitlements $(OUT)/signer
	@mkdir -p $(APP)/Resources
	@cp resources/Info.plist $(APP)/Info.plist
	@rsync -a --delete --exclude Info.plist --exclude '.*' resources/ $(APP)/Resources/
	@cp $(ENGINE)/metallib/*.metallib LICENSE THIRD_PARTY_NOTICES.md $(APP)/Resources/
	@$(call sign,$(APP)/Frameworks/libcexengine.dylib $(APP)/MacOS/cex $(APP)/MacOS/cex-tools)
	@$(call sign,$(if $(RELEASE),--entitlements scripts/cex.entitlements) $(OUT)/Cex.app)
	@echo "$(OUT)/Cex.app"
dmg: app
	@scripts/make-dmg.sh $(OUT) "$(SIGN)" "$(NOTARY)"

# Unit tests. `tests/unit/NAME.cpp` or `NAME.mm` tests the module NAME. SAN=thread selects another sanitizer.
SAN       ?= address,undefined
TEST      := $(OUT)/test-$(subst $(comma),-,$(SAN))
TESTFLAGS := $(COMMON) -O1 -g -I tests -fsanitize=$(SAN) -fno-sanitize-recover=all
TESTS     := $(basename $(notdir $(wildcard tests/unit/*.cpp tests/unit/*.mm)))
$(foreach m,$(MODULES),$(eval $(call module_rules,$m,$(TEST),$(TESTFLAGS))))
define test_rules
$(TEST)/unit/$1: $(wildcard tests/unit/$1.cpp tests/unit/$1.mm) tests/check.hpp $(call archives,$1,$(TEST))
	@mkdir -p $$(@D)
	$(Q)$(CXX) $(TESTFLAGS) $(if $(wildcard tests/unit/$1.mm),-fobjc-arc) $$< $(call archives,$1,$(TEST)) $(call libs,$1) -o $$@
test-$1: $(TEST)/unit/$1
	@CEX_RESOURCES=$(CURDIR)/resources $$< $(ONLY)
endef
$(foreach t,$(TESTS),$(eval $(call test_rules,$t)))
test: $(addprefix test-,$(TESTS))
# The complete app from the outside, without a window.
test-app: app
	@python3 -I tests/app.py $(APP)/MacOS/cex-app

# Programs that use a real speech model: `speech` tests the engine, `batch` is a tool for tests/accuracy.py, and `latency`
# measures a dictation. They need the metallib files next to them.
$(OUT)/test/batch $(OUT)/test/speech: $(OUT)/test/%: tests/%.cpp $(call archives,engine,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(CXXFLAGS) -I tests $< $(call link,engine,$(OBJ)) -o $@
	@cp $(ENGINE)/metallib/*.metallib $(@D)
DEPS_latency := dictation engine
$(OUT)/test/latency: bench/latency.mm tests/paste_fakes.h $(call archives,latency,$(OBJ))
	@mkdir -p $(@D)
	$(Q)$(CXX) $(CXXFLAGS) -I tests -fobjc-arc $< $(LDFLAGS) $(call archives,latency,$(OBJ)) $(call libs,latency) -o $@
	@cp $(ENGINE)/metallib/*.metallib $(@D)

clean:
	rm -rf build

.PHONY: app clean dmg test test-app FORCE $(addprefix test-,$(TESTS))
.SECONDARY:
-include $(shell find $(OBJ) $(TEST) -name '*.d' 2>/dev/null)
