FLAGS 				+= -DLIMEN_ENV_DREAMCAST
# DC_RELEASE=1: a release's program, its objects their own (.release), without what develops it on the console (lucid: its link, its KOS parts)
ifeq ($(DC_RELEASE),1)
	PREFIX 			:= $(PREFIX).release
	LUCID 			= 0
endif
# fmt without std::locale (its thousands separator fixed): a locale keeps iostreams' facets, a quarter of a megabyte
FLAGS 				+= -DFMT_STATIC_THOUSANDS_SEPARATOR="','"
REQ_DEPS 			+= $(if $(filter pvr,$(RENDERER)),pvr sh4zam meshoptimizer,opengl gldc) json:nlohmann zlib lz4 lua simd ctti fmt ttf ogg wav adp aica # openal aldc

INCS 				:= -I./dep/dreamcast/include $(INCS)

# Dependency Overrides
ifneq (,$(findstring gldc,$(REQ_DEPS)))
	DEPS 			+= -lGL
	FLAGS 			+= -DLIMEN_USE_OPENGL_GLDC
endif

# SH4ZAM (kos-ports): the SH4's matrix and vector instructions
ifneq (,$(findstring sh4zam,$(REQ_DEPS)))
	INCS 			+= -I$(KOS_PORTS)/include/sh4zam
	DEPS 			+= -lsh4zam
	FLAGS 			+= -DLIMEN_USE_SH4ZAM
endif

ifneq (,$(findstring aldc,$(REQ_DEPS)))
	DEPS 			+= -lAL -lpthread
	FLAGS 			+= -DLIMEN_USE_OPENAL_ALDC -DLIMEN_USE_ALUT
endif
ifneq (,$(findstring aica,$(REQ_DEPS)))
	FLAGS 			+= -DLIMEN_USE_AICA
endif

ifneq (,$(findstring ogg,$(REQ_DEPS)))
	FLAGS 			+= -DLIMEN_USE_TREMOR
	DEPS 			+= -ltremor
endif

ifneq (,$(findstring lua,$(REQ_DEPS)))
	DEPS 			+= -llua
	INCS 			+= -I$(KOS_PORTS)/include/lua
endif

ifneq (,$(findstring simd,$(REQ_DEPS)))
	FLAGS 			+= -DLIMEN_ENV_DREAMCAST_SIMD
endif

# lucid (its own project, ../dc-lucid by default): the console driven over its serial cable (a program's console, its files, shots, GDB)
# while it runs, when lucid's console side is built there and the program is started by its stub. LUCID=0 leaves it out
LUCID_DIR 			?= ../dc-lucid
ifneq ($(LUCID),0)
ifneq (,$(wildcard $(LUCID_DIR)/build_dc/liblucid.a))
	INCS 			+= -I$(LUCID_DIR)/include
	LIBS 			+= -L$(LUCID_DIR)/build_dc
	DEPS 			+= -llucid
	FLAGS 			+= -DLIMEN_USE_LUCID
endif
endif

DEPS 				+= -lkallisti -lc -lm -lgcc -lstdc++

SRCS_DLL 			= $(shell find $(ENGINE_SRC_DIR) -name "*.cpp") $(shell find $(DEP_SRC_DIR) -name "*.cpp")
SRCS_DLL_C 			= $(shell find $(ENGINE_SRC_DIR) -name "*.c") $(shell find $(DEP_SRC_DIR) -name "*.c")
# the unit tests stay off the disc (1.3 MB of the binary, kept by their registration): DC_TESTS=1 builds them in
ifneq ($(DC_TESTS),1)
	SRCS_DLL 		:= $(filter-out %tests.cpp,$(SRCS_DLL)) $(filter %/utils/tests/tests.cpp,$(SRCS_DLL)) # (but the framework: `test` finds none)
endif
# the PC's tools stay off the disc: recording and playing demos (demo.h's session is nothing here), the town generator, the editor's patching of
# JSON files
SRCS_DLL 			:= $(filter-out %/engine/demo/demo.cpp %/engine/procgen/town.cpp %/engine/procgen/town_graph.cpp %/engine/procgen/wfc.cpp %/engine/editor/patch.cpp,$(SRCS_DLL))
SRCS_DLL 			:= $(filter-out %/engine/demo/tests.cpp %/engine/procgen/town_tests.cpp %/engine/procgen/wfc_tests.cpp,$(SRCS_DLL)) # (their tests too)
OBJS_DLL 			= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_DLL)) $(patsubst %.c,%.$(PREFIX).o,$(SRCS_DLL_C)) 
OBJS 				= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_DLL)) $(patsubst %.c,%.$(PREFIX).o,$(SRCS_DLL_C)) $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS))
KOS_AR     			= $(KOS_CC_BASE)/bin/sh-elf-gcc-ar
KOS_RANLIB 			= $(KOS_CC_BASE)/bin/sh-elf-gcc-ranlib
KOS_READELF 		= $(KOS_CC_BASE)/bin/$(KOS_CC_PREFIX)-readelf
# the symbols a loaded ELF addon can resolve: generated from the engine image, as KOS's loader patches undefined symbols through export_lookup
EXPORT_STAGE 		= $(BIN_DIR)/exe/$(TARGET_NAME).$(PREFIX).exports-stage$(TARGET_EXTENSION)
EXPORT_SRC 			= ./bin/dreamcast/generated/limen_exports.cpp
EXPORT_OBJ 			= $(patsubst %.cpp,%.$(PREFIX).o,$(EXPORT_SRC))
# DC_ADDONS: the .elf files of the modules the disc loads, a table in the program of what they import (KB); or `all`, for any module: every
# global the engine has kept (each named to the linker as undefined, a root its gc keeps: ~0.85 MB of code) and listed with its address in
# limen.syms on the disc, made from the same link and read only while a library opens. None: no native addons
EXPORT_LIST 		= ./bin/dreamcast/generated/limen_exports.list
EXPORT_KEEP 		= ./bin/dreamcast/generated/limen_exports.keep
ENGINE_SYMBOLS 		= ./bin/dreamcast/generated/limen.syms
LINK_ID 			= ./bin/dreamcast/generated/limen.link-id
ifneq ($(DC_ADDONS),)
	ifeq ($(DC_ADDONS),1)
		$(error DC_ADDONS takes the .elf files of the modules the disc loads, or all)
	endif
	ifeq ($(DC_ADDONS),all)
		ENGINE_EXPORTS = $(EXPORT_KEEP)
		ENGINE_EXPORTS_LINK = -Wl,@$(EXPORT_KEEP) -Wl,--defsym=___kos_romdisk=0 # (KOS's romdisk mount, kept, names a romdisk there is none of, as in the stage)
	else
		ENGINE_EXPORTS = $(EXPORT_OBJ)
		ENGINE_EXPORTS_LINK = $(EXPORT_OBJ)
	endif
endif
# (what DC_ADDONS was, rewritten only when it changes: the table is made again, and the program linked again with it or without one)
EXPORT_LISTED := $(shell mkdir -p $(dir $(EXPORT_LIST)); echo '$(DC_ADDONS)' | cmp -s - $(EXPORT_LIST) || echo '$(DC_ADDONS)' > $(EXPORT_LIST))
# what KOS's own table has: a C symbol of the engine's is exported unless KOS exports it already
KOS_EXPORT_LISTS 	= $(KOS_BASE)/kernel/exports.txt $(KOS_BASE)/kernel/arch/dreamcast/exports.txt $(KOS_BASE)/kernel/arch/dreamcast/exports-pristine.txt
# a DC addon linker script: KOS's script plus the constructor/destructor arrays the loader maps but does not run
ADDON_LDSCRIPT 		= ./bin/dreamcast/generated/limen_addon.xr
ADDON_OUT 			?= $(BIN_DIR)/addon.elf
ADDON_NAME 			?= $(basename $(notdir $(ADDON_OUT)))
DC_ADDON_FLAGS 		= $(FLAGS) $(INCS) -D_arch_dreamcast -D_arch_sub_pristine -DLIMEN_BUILDING_ADDON -DLIMEN_ADDON_CTORS -fno-lto -fno-use-cxa-atexit -Wl,--no-gc-sections -Wl,-d -Wl,-r -Wl,-S -Wl,-x -Wl,-T $(ADDON_LDSCRIPT) -nostartfiles -nodefaultlibs
DC_ADDON_LIBS 		= $(KOS_LIB_PATHS) -Wl,--start-group -lgcc -Wl,--end-group
ISO_TYPE 			= cdi
DC_STAGE_EXCLUDE 	= *.pdb *.glb *.bsp *.ztmp *.msgpack.lz4
ISO_IGNORE 			= $(foreach e,$(DC_STAGE_EXCLUDE),--ignore "$(subst *,,$(e))")
# the disc: bin/data without what only the PC reads or writes, with only these of its scenes, then bin/dreamcast/data over it (a file of the same name replaces one)
# of cache/ only what the PC converted for it (textures, sounds); no JSON caches (*.msgpack.lz4): the PC's are of its files (named by the path asked for: the Dreamcast's own configs have the same names), and on a disc every file has one time, so a stale one wins
DC_STAGE_CACHE 		= *.dtex *.adp *.desc
DC_SCENES 			?= startmenu dctest dev
DC_STAGE 			= ./bin/dreamcast/stage
DC_STAGE_SKIP 		= ./demos ./shaders ./scenes ./configs/openvr

$(PREFIX): $(TARGET) ./bin/dreamcast/$(TARGET_NAME).cdi

$(EX_DLL): FLAGS += -DLIMEN_EXPORTS
$(EX_DLL): $(OBJS_DLL)
	#cp $@ $(ENGINE_LIB_DIR)/$(PREFIX_PATH)/$(BASE_DLL)



./bin/dreamcast/romdisk.img:
	$(KOS_GENROMFS) -f ./bin/dreamcast/romdisk.img -d ./bin/dreamcast/romdisk/ -v

./bin/dreamcast/romdisk.o: ./bin/dreamcast/romdisk.img
	$(KOS_BASE)/utils/bin2o/bin2o ./bin/dreamcast/romdisk.img romdisk ./bin/dreamcast/romdisk.o

$(EXPORT_STAGE): $(OBJS)
	$(CXX) $(FLAGS) $(INCS) -D_arch_dreamcast -D_arch_sub_pristine -fno-lto -Wall -fno-builtin -ml -Wl,-Ttext=0x8c010000 -T$(KOS_BASE)/utils/ldscripts/shlelf.xc -nostartfiles -nodefaultlibs $(KOS_LIB_PATHS) $(LIBS) -Wl,--no-gc-sections -Wl,--defsym=___kos_romdisk=0 -Wl,--defsym=_limen_link_id=0 -o $(EXPORT_STAGE) $(OBJS) $(KOS_KOS_INIT) -Wl,--start-group $(DEPS) -Wl,--end-group

# what of a readelf listing a native addon resolves against, after KOS's own lists (read first: what KOS's table has already) and the runtime's
# named by hand: the modules' undefined symbols (wanted=undefined) or every global the engine defines; out: a table of them in the program
# (table), the linker's list of them to keep (keep), or limen.syms, their addresses in the link with its id (symbols)
EXPORT_AWK = \
	BEGIN { split( "_fprintf _snprintf _fopen _fclose _fread _fwrite _fputs _fputc ___cxa_atexit ___dso_handle", listed, " " ); for ( i in listed ) manual[listed[i]] = 1; } \
	FILENAME != "-" { if ( NF && $$1 !~ /^\#/ && $$1 != "include" ) kos["_" $$1] = 1; next; } \
	$$1 ~ /^[0-9]+:$$/ && $$4 != "TLS" && $$8 != "" && ( $$5 == "GLOBAL" || $$5 == "WEAK" || ( out == "symbols" && $$8 in manual ) ) && ( wanted == "undefined" ? $$7 == "UND" : ( $$4 != "UND" && $$7 != "UND" && $$7 != "ABS" ) ) { \
		s = $$8; \
		if ( s == "limen_engine_exports" || s == "_limen_engine_exports" || s ~ /^limen_ex_/ || s ~ /^_limen_ex_/ || s == "_limen_link_id" ) next; \
		if ( s ~ /\.lto_priv\./ || s ~ /\.isra\./ || s ~ /\.constprop\./ || s ~ /\.part\./ || s ~ /\.cold\./ || s ~ /\.clone\./ ) next; \
		if ( ( s ~ /^_[a-z]/ || s ~ /^___/ ) && ( s in kos || ( out != "symbols" && s in manual ) ) ) next; \
		if ( seen[s]++ ) next; \
		n++; \
		name[n] = s; \
		address[n] = $$2; \
		exportName[n] = ( substr( s, 1, 1 ) == "_" ) ? substr( s, 2 ) : s; \
	} \
	END { \
		if ( out == "symbols" ) { print "limen-symbols " id; for ( i = 1; i <= n; ++i ) print address[i] " " exportName[i]; exit; } \
		if ( out == "keep" ) { for ( i = 1; i <= n; ++i ) print "--undefined=" name[i]; for ( m in manual ) print "--undefined=" m; exit; } \
		print "\#include <kos/exports.h>"; \
		print "\#include <stdint.h>"; \
		print "extern \"C\" {"; \
		for ( i = 1; i <= n; ++i ) print "extern char limen_ex_" i " asm(\"" name[i] "\");"; \
		print "extern char limen_ex_rt_fprintf asm(\"_fprintf\");"; \
		print "extern char limen_ex_rt_snprintf asm(\"_snprintf\");"; \
		print "extern char limen_ex_rt_fopen asm(\"_fopen\");"; \
		print "extern char limen_ex_rt_fclose asm(\"_fclose\");"; \
		print "extern char limen_ex_rt_fread asm(\"_fread\");"; \
		print "extern char limen_ex_rt_fwrite asm(\"_fwrite\");"; \
		print "extern char limen_ex_rt_fputs asm(\"_fputs\");"; \
		print "extern char limen_ex_rt_fputc asm(\"_fputc\");"; \
		print "extern char limen_ex_rt_cxa_atexit asm(\"___cxa_atexit\");"; \
		print "extern char limen_ex_rt_dso_handle asm(\"___dso_handle\");"; \
		print "export_sym_t limen_engine_exports[] = {"; \
		for ( i = 1; i <= n; ++i ) print "  { \"" exportName[i] "\", (uintptr_t) &limen_ex_" i " },"; \
		print "  { \"fprintf\", (uintptr_t) &limen_ex_rt_fprintf },"; \
		print "  { \"snprintf\", (uintptr_t) &limen_ex_rt_snprintf },"; \
		print "  { \"fopen\", (uintptr_t) &limen_ex_rt_fopen },"; \
		print "  { \"fclose\", (uintptr_t) &limen_ex_rt_fclose },"; \
		print "  { \"fread\", (uintptr_t) &limen_ex_rt_fread },"; \
		print "  { \"fwrite\", (uintptr_t) &limen_ex_rt_fwrite },"; \
		print "  { \"fputs\", (uintptr_t) &limen_ex_rt_fputs },"; \
		print "  { \"fputc\", (uintptr_t) &limen_ex_rt_fputc },"; \
		print "  { \"__cxa_atexit\", (uintptr_t) &limen_ex_rt_cxa_atexit },"; \
		print "  { \"__dso_handle\", (uintptr_t) &limen_ex_rt_dso_handle },"; \
		print "  { nullptr, 0 }"; \
		print "};"; \
		print "}"; \
	}

# a table of what the modules import
$(EXPORT_SRC): $(filter-out all,$(DC_ADDONS)) $(EXPORT_LIST)
	@mkdir -p $(dir $@)
	@$(KOS_READELF) -sW $(DC_ADDONS) | awk -v wanted=undefined -v out=table '$(EXPORT_AWK)' $(KOS_EXPORT_LISTS) - > $@
# every global the engine defines (the stage, linked keeping all), for the linker to keep
$(EXPORT_KEEP): $(EXPORT_STAGE) $(EXPORT_LIST)
	@mkdir -p $(dir $@)
	@$(KOS_READELF) -sW $(EXPORT_STAGE) | awk -v wanted=defined -v out=keep '$(EXPORT_AWK)' $(KOS_EXPORT_LISTS) - > $@

$(EXPORT_OBJ): $(EXPORT_SRC)
	$(CXX) $(FLAGS) $(INCS) -fno-lto -c $< -o $@

$(ADDON_LDSCRIPT):
	@mkdir -p $(dir $@)
	@printf 'INCLUDE %s\nSECTIONS\n{\n  .ctors : { ___ctors = .; KEEP(*(SORT(.ctors.*))) KEEP(*(.ctors)) ___ctors_end = .; }\n  .init_array : { ___init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) ___init_array_end = .; }\n  .rela.init_array 0 : { *(.rela.init_array) }\n  .dtors : { ___dtors = .; KEEP(*(SORT(.dtors.*))) KEEP(*(.dtors)) ___dtors_end = .; }\n  .fini_array : { ___fini_array_start = .; KEEP(*(SORT(.fini_array.*))) KEEP(*(.fini_array)) ___fini_array_end = .; }\n  .rela.fini_array 0 : { *(.rela.fini_array) }\n}\n' $(KOS_BASE)/loadable/shlelf_dc.xr > $@

# (each link has an id of its own, limen_link_id: a limen.syms says the link it lists)
$(TARGET): $(OBJS) $(ENGINE_EXPORTS) $(EXPORT_LIST) #./bin/dreamcast/romdisk.o
	@mkdir -p $(dir $(LINK_ID)); od -An -N4 -tx4 /dev/urandom | tr -d ' \n' > $(LINK_ID)
	$(CXX) $(FLAGS) $(INCS) -D_arch_dreamcast -D_arch_sub_pristine -Wall -fno-builtin -ml -Wl,-Ttext=0x8c010000 -T$(KOS_BASE)/utils/ldscripts/shlelf.xc -nostartfiles -nodefaultlibs $(KOS_LIB_PATHS) $(LIBS) -o $(TARGET) $(OBJS) $(ENGINE_EXPORTS_LINK) -Wl,--defsym=_limen_link_id=0x$$(cat $(LINK_ID)) $(KOS_KOS_INIT) -Wl,--start-group $(DEPS) -Wl,--end-group
	cp $(TARGET) $(TARGET).unstripped
	$(KOS_STRIP) --strip-debug $(TARGET) # (its function names kept: lucid's profile and crash reports name them; a disc loads only what is loaded)
	$(if $(filter all,$(DC_ADDONS)),@$(KOS_READELF) -sW $(TARGET).unstripped | awk -v wanted=defined -v out=symbols -v id=$$(cat $(LINK_ID)) '$(EXPORT_AWK)' $(KOS_EXPORT_LISTS) - > $(ENGINE_SYMBOLS),@rm -f $(ENGINE_SYMBOLS))

.PHONY: dc-stage
dc-stage:
	rm -rf $(DC_STAGE)
	mkdir -p $(DC_STAGE)
	cd ./bin/data && find . \( $(foreach d,$(DC_STAGE_SKIP),-path $(d) -o) -false \) -prune -o -type f $(foreach e,$(DC_STAGE_EXCLUDE),! -name '$(e)') -print | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cd ./bin/data && { find ./scenes -maxdepth 1 -type f; find $(addprefix ./scenes/,$(DC_SCENES)) -type f $(foreach e,$(DC_STAGE_EXCLUDE),! -name '$(e)'); } | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cd ./bin/user && find ./cache -maxdepth 1 -type f \( $(foreach e,$(DC_STAGE_CACHE),-name '$(e)' -o) -false \) | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cp -r ./bin/dreamcast/data/. $(DC_STAGE)/
	# the add-ons' common packs (exporter.addons common: what scenes so exported read of a game, neither its library nor the game being on a disc)
	cd ./bin/addons && for addon in */; do if [ -f "$${addon}common.$(PACK_EXTENSION)" ]; then mkdir -p "../dreamcast/stage/addons/$$addon" && cp "$${addon}addon.json" "$${addon}common.$(PACK_EXTENSION)" "../dreamcast/stage/addons/$$addon"; fi; done
	[ ! -f $(ENGINE_SYMBOLS) ] || cp $(ENGINE_SYMBOLS) $(DC_STAGE)/limen.syms # (DC_ADDONS=all: the engine's symbols, of the program on the disc)

./bin/dreamcast/$(TARGET_NAME).$(ISO_TYPE): $(TARGET) dc-stage
	$(KOS_BASE)/utils/gd-rom/bin/gd-rom --elf $(TARGET) --output ./bin/dreamcast/$(TARGET_NAME).$(ISO_TYPE) $(ISO_IGNORE) -g "$(TARGET_NAME)" $(DC_STAGE)/

# a disc of lucid's loader and the stage: booted once, the program then comes over the cable (lucid push)
lucid-cdi: dc-stage
	$(KOS_BASE)/utils/gd-rom/bin/gd-rom --elf $(LUCID_DIR)/build_dc/lucid-loader.elf --output ./bin/dreamcast/lucid.cdi $(ISO_IGNORE) -g "lucid" $(DC_STAGE)/

cdi: dc-stage
	$(KOS_BASE)/utils/gd-rom/bin/gd-rom --elf $(TARGET) --output ./bin/dreamcast/$(TARGET_NAME).cdi $(ISO_IGNORE) -g "$(TARGET_NAME)" $(DC_STAGE)/

gdi: dc-stage
	$(KOS_BASE)/utils/gd-rom/bin/gd-rom --elf $(TARGET) --output ./bin/dreamcast/$(TARGET_NAME).gdi $(ISO_IGNORE) -g "$(TARGET_NAME)" $(DC_STAGE)/

# a release's disc: the stage without what the Dreamcast never reads (the PC's of what it has its own of: `pack strip`), by the PC's build
.PHONY: dc-strip
dc-strip: dc-stage
	printf 'pack strip ./dreamcast/stage dreamcast\nquit\n' | ./program.sh --headless

# (`make ARCH=dreamcast RENDERER=pvr DC_RELEASE=1 gdi-release`: the release's program, without lucid)
ifneq ($(filter gdi-release,$(MAKECMDGOALS)),)
ifneq ($(DC_RELEASE),1)
$(error gdi-release makes a release's disc: add DC_RELEASE=1)
endif
endif
gdi-release: $(TARGET) dc-strip
	$(KOS_BASE)/utils/gd-rom/bin/gd-rom --elf $(TARGET) --output ./bin/dreamcast/$(TARGET_NAME).gdi $(ISO_IGNORE) -g "$(TARGET_NAME)" $(DC_STAGE)/

run-cdi:
	$(KOS_EMU) ./bin/dreamcast/$(TARGET_NAME).cdi

debug-cdi:
	$(KOS_EMU_DEBUG) ./bin/dreamcast/$(TARGET_NAME).cdi $(TARGET).unstripped

run-gdi:
	$(KOS_EMU) ./bin/dreamcast/$(TARGET_NAME).gdi

debug-gdi:
	$(KOS_EMU_DEBUG) ./bin/dreamcast/$(TARGET_NAME).gdi $(TARGET).unstripped

clean-dreamcast:
	@-rm ./bin/dreamcast/build/*
	@-rm ./bin/dreamcast/romdisk.*
	@-rm ./bin/dreamcast/$(TARGET_NAME).*
	@-rm -f $(EXPORT_SRC) $(EXPORT_OBJ) $(EXPORT_STAGE) $(ADDON_LDSCRIPT) $(BIN_DIR)/test_addon.elf