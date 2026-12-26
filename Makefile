# Defaults
DEFAULTS_DIR := ./makefiles/defaults
_mkdir := $(shell mkdir -p $(DEFAULTS_DIR))

ifeq ($(origin ARCH),undefined)
	ARCH := $(shell cat "$(DEFAULTS_DIR)/arch" 2>/dev/null)
endif
ifeq ($(strip $(ARCH)),)
	ifeq ($(OS),Windows_NT)
		ARCH := win64
	else
		UNAME_S := $(shell uname -s)
		ifeq ($(UNAME_S),Linux)
			ARCH := linux
		else
			$(warning Unknown host '$(UNAME_S)', defaulting ARCH to linux)
			ARCH := linux
		endif
	endif
	_write_arch := $(shell echo -n "$(ARCH)" > "$(DEFAULTS_DIR)/arch")
endif

ifeq ($(origin COMPILER),undefined)
	COMPILER := $(shell cat "$(DEFAULTS_DIR)/cc" 2>/dev/null)
endif
ifeq ($(strip $(COMPILER)),)
	ifneq ($(shell command -v gcc 2>/dev/null),)
		COMPILER := gcc
	else ifneq ($(shell command -v clang 2>/dev/null),)
		COMPILER := clang
	else
		$(warning No gcc or clang found, defaulting COMPILER to gcc)
		COMPILER := gcc
	endif
	_write_cc := $(shell echo -n "$(COMPILER)" > "$(DEFAULTS_DIR)/cc")
endif

# the backends built in: RENDERER names one (a build of it alone, program.<arch>.<cc>.<renderer>), else the platform's all in one binary (program.<arch>.<cc>),
# which picks one at launch: --renderer, LIMEN_RENDERER, engine.renderer (bin/exe/default/renderer is what program.sh asks for)
RENDERER ?=

TARGET_NAME			= program
TARGET_EXTENSION	= .exe
DLIB_EXTENSION		= .dll
SLIB_EXTENSION		= .a
PREFIX				= $(ARCH).$(COMPILER)$(if $(RENDERER),.$(RENDERER))

# Basic Paths
CXX 				:= $(CDIR)$(CXX)
BIN_DIR 			+= ./bin

ENGINE_SRC_DIR 		+= ./engine/src
ENGINE_INC_DIR 		+= ./engine/inc
ENGINE_LIB_DIR 		+= ./engine/lib
DEP_SRC_DIR 		+= ./dep/src
CLIENT_SRC_DIR 		+= ./client

# Base Flags
OPTIMIZATIONS 		= -O3 -fstrict-aliasing -DLIMEN_NO_EXCEPTIONS
WARNINGS 			= -Wall -Wno-unknown-pragmas -Wno-unused-function -Wno-unused-variable -Wno-switch -Wno-reorder -Wno-sign-compare -Wno-unused-but-set-variable -Wno-ignored-attributes -Wno-narrowing -Wno-misleading-indentation
FLAGS 				+= -std=c++2b $(OPTIMIZATIONS) $(WARNINGS) -fdiagnostics-color=always
# a native addon loads only signed by a publisher of engine.addons.publishers (and enabled by the user): ADDONS_UNSIGNED=1 builds an engine
# that loads unsigned ones too (still each enabled by the user). (The Dreamcast never asks for a signature)
ifeq ($(ADDONS_UNSIGNED),1)
	FLAGS 			+= -DLIMEN_ADDONS_UNSIGNED=1
endif

# Base Library Definitions
LIB_NAME 			+= limen
PREFIX_PATH 		= $(ARCH)/$(COMPILER)$(if $(RENDERER),/$(RENDERER))
INC_DIR 			+= $(ENGINE_INC_DIR)
LIB_DIR 			+= $(ENGINE_LIB_DIR)

INCS 				+= -I$(ENGINE_INC_DIR) -I./dep/include/
LIBS 				+= -L$(ENGINE_LIB_DIR) -L$(LIB_DIR)/$(PREFIX_PATH)/ -L$(LIB_DIR)/$(ARCH)/$(COMPILER)/ -L$(LIB_DIR)/$(ARCH)/
LINKS 				+= $(LIMEN_LIBS) $(LIBS) $(DEPS)

# DLL
SRCS_DLL 			:= $(shell find $(ENGINE_SRC_DIR) -name "*.cpp") $(shell find $(DEP_SRC_DIR) -name "*.cpp")
SRCS_DLL_C 			:= $(shell find $(ENGINE_SRC_DIR) -name "*.c") $(shell find $(DEP_SRC_DIR) -name "*.c")
OBJS_DLL 			+= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_DLL)) $(patsubst %.c,%.$(PREFIX).o,$(SRCS_DLL_C))
BASE_DLL 			+= lib$(LIB_NAME)

IM_DLL 				+= $(ENGINE_LIB_DIR)/$(PREFIX_PATH)/$(BASE_DLL)$(DLIB_EXTENSION)
EX_DLL 				+= $(BIN_DIR)/exe/lib/$(PREFIX_PATH)/$(BASE_DLL)$(DLIB_EXTENSION)

# Executable
SRCS 				:= $(shell find $(CLIENT_SRC_DIR) -name "*.cpp")
OBJS 				+= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS))
TARGET 				+= $(BIN_DIR)/exe/$(TARGET_NAME).$(PREFIX)$(TARGET_EXTENSION)

# Shaders
SRCS_SHADERS 		:= $(shell find bin/data/shaders/ -name "*.slang")
TARGET_SHADERS 		+= $(patsubst %.slang,%.spv,$(SRCS_SHADERS))

.FORCE:

include makefiles/platforms/$(ARCH).$(COMPILER).mk

ifneq (,$(findstring win64,$(ARCH)))
	include makefiles/platforms/win64.mk
else ifneq (,$(findstring linux,$(ARCH)))
	include makefiles/platforms/linux.mk
else ifneq (,$(findstring dreamcast,$(ARCH)))
	include makefiles/platforms/dreamcast.mk
endif

# Source and Dark (addons/source, addons/dark, owner 12-25): game modes built as native addons into bin/addons/<name>/, or with GAMES_LINKED=1
# compiled into the engine as before (Windows' default until the engine exports what they call). The Dreamcast plays their exports
GAMES 				:= $(if $(findstring dreamcast,$(ARCH)),,source dark)
ifneq (,$(findstring win64,$(ARCH)))
	GAMES_LINKED 	?= 1
endif
GAMES_LINKED 		?= 0
ifeq ($(GAMES_LINKED),1)
	SRCS_DLL 		+= $(foreach game,$(GAMES),$(shell find ./addons/$(game)/src -name "*.cpp"))
	GAMES_LINKED_OBJS := $(patsubst %.cpp,%.$(PREFIX).o,$(foreach game,$(GAMES),$(shell find ./addons/$(game)/src -name "*.cpp"))) # (in OBJS_DLL, read from SRCS_DLL as it is used)
	INCS 			+= $(foreach game,$(GAMES),-I./addons/$(game)/inc)
else
	REQ_DEPS 		:= $(filter-out valve lgs,$(REQ_DEPS))
endif
# (the platform's rule for the engine's library named its objects before these were added)
$(EX_DLL): $(GAMES_LINKED_OBJS)

include makefiles/dependencies.mk

# (after the platform's makefile: it may name the renderer)
.DEFAULT_GOAL := $(PREFIX)
.PHONY: $(PREFIX) clean run run-debug clean-shaders backup

# Build Rules
$(PREFIX): $(EX_DLL) $(TARGET) $(TARGET_SHADERS)

ifeq ($(ARCH),dreamcast)
# the fixture addon as a KOS loadable ELF; not under addons/, so a normal run never loads it
TEST_ADDON_SRC := ./engine/test/addon.cpp
TEST_ADDON := $(BIN_DIR)/test_addon.elf
$(PREFIX): $(TEST_ADDON)
$(TEST_ADDON): $(TEST_ADDON_SRC) engine/inc/limen/ext/dreamcast/addon.h $(ADDON_LDSCRIPT)
	$(CXX) $(DC_ADDON_FLAGS) -o $@ $(TEST_ADDON_SRC) $(DC_ADDON_LIBS)
# a DC native addon from any source: make ARCH=dreamcast COMPILER=gcc RENDERER=pvr dc-addon ADDON_SRC=... [ADDON_OUT=...] [ADDON_NAME=...]
.PHONY: dc-addon
dc-addon: $(ADDON_LDSCRIPT)
	@test -n "$(strip $(ADDON_SRC))" || { echo "dc-addon: set ADDON_SRC=path/to/addon.cpp"; exit 1; }
	@mkdir -p $(dir $(ADDON_OUT))
	$(CXX) $(DC_ADDON_FLAGS) $(if $(strip $(ADDON_NAME)),-DLIMEN_ADDON_NAME=\"$(ADDON_NAME)\") -o $(ADDON_OUT) $(ADDON_SRC) $(DC_ADDON_LIBS)
else
# the fixture addon the module tests load; not under addons/, so a normal run never loads it
TEST_ADDON_SRC := ./engine/test/addon.cpp
TEST_ADDON := $(BIN_DIR)/test_addon$(DLIB_EXTENSION)
$(PREFIX): $(TEST_ADDON)
$(TEST_ADDON): $(TEST_ADDON_SRC) $(EX_DLL)
	$(CXX) $(FLAGS) -shared -o $(TEST_ADDON) $(TEST_ADDON_SRC) $(LIBS) $(INCS) -l$(LIB_NAME) $(ADDON_DEPS)
endif

# a game addon: its objects with its own define and headers, its library against the engine's, beside its addon.json and data
ifneq ($(GAMES_LINKED),1)
define GAME_ADDON
GAME_$(1)_OBJS 		:= $$(patsubst %.cpp,%.$$(PREFIX).game.o,$$(shell find ./addons/$(1)/src -name "*.cpp"))
GAME_$(1)_LIB 		:= $$(BIN_DIR)/addons/$(1)/$(1)$$(DLIB_EXTENSION)
GAME_LIBS 			+= $$(GAME_$(1)_LIB)
GAME_OBJS 			+= $$(GAME_$(1)_OBJS)
$$(GAME_$(1)_OBJS): FLAGS += -DLIMEN_USE_$(2) -DLIMEN_ADDON_GAME=1 # (no LIMEN_EXPORTS: the engine's LIMEN_API imported; its own declarations unmarked)
$$(GAME_$(1)_OBJS): INCS += -I./addons/$(1)/inc
$$(PREFIX): $$(GAME_$(1)_LIB)
$$(GAME_$(1)_LIB): $$(GAME_$(1)_OBJS) $$(EX_DLL)
	@mkdir -p $$(dir $$@) $$(BIN_DIR)/exe/built
	$$(CXX) $$(FLAGS) -shared -o $$@ $$(GAME_$(1)_OBJS) $$(LIBS) -l$$(LIB_NAME) $$(ADDON_DEPS)
	@sha512sum $$@ | cut -d' ' -f1 > $$(BIN_DIR)/exe/built/$$(notdir $$@).sha512 # (a dev build trusts what it built: addon.cpp builtHash)
endef
$(if $(findstring source,$(GAMES)),$(eval $(call GAME_ADDON,source,VALVE)))
$(if $(findstring dark,$(GAMES)),$(eval $(call GAME_ADDON,dark,LGS)))
-include $(GAME_OBJS:.o=.d)
endif
# a pack's file extension (config.h's LIMEN_PACK_EXTENSION), told the compiler when it is not the default; every object is rebuilt as it changes
# (its stamp is as old as can be until then: one there for the first time rebuilds nothing)
PACK_EXTENSION 		?= pack
ifneq ($(PACK_EXTENSION),pack)
	FLAGS 			+= -DLIMEN_PACK_EXTENSION='"$(PACK_EXTENSION)"'
endif
PACK_STAMP 			:= ./engine/src/pack.$(PREFIX).tmp
PACK_WAS 			:= $(shell cat $(PACK_STAMP) 2>/dev/null)
ifeq ($(PACK_WAS)$(PACK_EXTENSION),pack)
$(shell echo "pack" > $(PACK_STAMP); touch -d @0 $(PACK_STAMP))
else ifneq ($(PACK_WAS),$(PACK_EXTENSION))
$(shell echo "$(PACK_EXTENSION)" > $(PACK_STAMP))
endif
# (an addon's objects apart from the same sources linked in: switching GAMES_LINKED never links the other's)
%.$(PREFIX).game.o: %.cpp $(PACK_STAMP)
	$(CXX) $(FLAGS) -MMD -MP $(INCS) -c $< -o $@
# what the engine compiles differently linked or not is rebuilt as GAMES_LINKED changes
GAMES_STAMP 		:= ./engine/src/engine/games.$(PREFIX).tmp
GAMES_WAS 			:= $(shell cat $(GAMES_STAMP) 2>/dev/null)
ifneq ($(GAMES_WAS),$(GAMES_LINKED))
$(shell echo "$(GAMES_LINKED)" > $(GAMES_STAMP))
endif
./engine/src/engine/ext.$(PREFIX).o: $(GAMES_STAMP)

# -MMD -MP: each object also writes a %.d next to it listing the headers it included, so a header edit rebuilds exactly the objects that use it
%.$(PREFIX).o: %.cpp $(PACK_STAMP)
	$(CXX) $(FLAGS) -MMD -MP $(INCS) -c $< -o $@

%.$(PREFIX).o: %.c $(PACK_STAMP)
	$(CC) $(FLAGS) -MMD -MP $(INCS) -c $< -o $@

-include $(OBJS_DLL:.o=.d) $(OBJS:.o=.d)

ifneq ($(ARCH),dreamcast)

$(TARGET): $(OBJS) $(EX_DLL)
	$(CXX) $(FLAGS) $(OBJS) $(LIBS) $(INCS) $(LINKS) -l$(LIB_NAME) -o $(TARGET)
endif

# SPIR-V 1.3 on purpose: SPIRV-Cross hides any global not listed in the entry point interface from 1.4 on, and Slang only lists the ones the code touches,
# so unused-but-declared resources would vanish from the engine's reflection and shift every descriptor after them
# Slang is compiled like glslc was: unoptimized (spirv-opt does the rest), and with every declared resource kept so the descriptor layout matches what the engine binds
# matrices are column major so they line up with what the engine uploads (note that Slang indexes them as [row][column])
# every shader's `.spv.d` is what Slang says it read (the headers it includes), so a change to a `.slangh` rebuilds what includes it: the dependency lists are made with the shader, with
# the paths relative to here (Slang writes them absolute, which breaks when the tree moves)
# (the deferred shading is one entry point with the shading and every pass of the GI in it, and what the optimizer does to a call of a function is put the function there: 2.2 MB of it from 0.3, which a driver spends a
# minute or more compiling where it spends under half that for what Slang made, for the same frames at the same speed. So it is left as Slang made it; the shaders that are small keep the optimizer)
SPV_OPTIMIZE ?= 1
# (the shaders are made with the views of the GI that a developer looks at only when asked: `make shaders GI_DEBUG=1`, after the ones that were made without are removed)
GI_DEBUG ?= 0
# (and how the GI is given to a driver, see comp.slangh: loops that are not unrolled)
GI_UNROLL ?= 1
bin/data/shaders/display/deferred/comp/%.spv: SPV_OPTIMIZE :=
bin/data/shaders/display/gi/%.spv: SPV_OPTIMIZE :=
# (the forward pass lights by the GI as well)
bin/data/shaders/base/graph/%.spv: SPV_OPTIMIZE :=
%.spv: %.slang
	$(SLANGC) -target spirv -profile spirv_1_3 -O0 -preserve-params -matrix-layout-column-major -warnings-disable 41012 -DGI_DEBUG=$(GI_DEBUG) -DGI_UNROLL=$(GI_UNROLL) -I engine/inc -depfile $@.d -o $@ $<
	@-sed -i "s#$(CURDIR)/##g" $@.d
	@-$(SPV_LINTER) $@
	@-$(if $(SPV_OPTIMIZE),$(SPV_OPTIMIZER) --max-id-bound=16777215 --preserve-bindings --preserve-spec-constants -O $@ -o $@)

# a header that is gone (renamed, deleted) is rebuilt for, not an error about a missing prerequisite: the shaders' own and the engine's they include
%.slangh: ;
%.h: ;
# the shaders that have no dependency list yet (built before there were any) depend on every header, once: it is made with the rebuild
SHADER_HEADERS 		:= $(shell find bin/data/shaders/ -name "*.slangh")
$(foreach spv,$(TARGET_SHADERS),$(if $(wildcard $(spv).d),,$(eval $(spv): $(SHADER_HEADERS))))
-include $(addsuffix .d,$(TARGET_SHADERS))

shaders: $(TARGET_SHADERS)

clean:
	@-rm $(EX_DLL)
	@-rm $(TARGET)

	@-rm -f $(OBJS_DLL)
	@-rm -f $(OBJS)
	@-rm -f $(BIN_DIR)/test_addon$(DLIB_EXTENSION) $(BIN_DIR)/test_addon.elf
	@-rm -f $(GAME_OBJS) $(GAME_LIBS)

clean-shaders:
	@-rm -f $(TARGET_SHADERS)

run:
	@echo -n $(ARCH) > "./bin/exe/default/arch"
	@echo -n $(COMPILER) > "./bin/exe/default/cc"
	$(if $(RENDERER),@echo -n $(RENDERER) > "./bin/exe/default/renderer")
	./program.sh

run-debug:
	@echo -n $(ARCH) > "./bin/exe/default/arch"
	@echo -n $(COMPILER) > "./bin/exe/default/cc"
	$(if $(RENDERER),@echo -n $(RENDERER) > "./bin/exe/default/renderer")
	./debug.sh

