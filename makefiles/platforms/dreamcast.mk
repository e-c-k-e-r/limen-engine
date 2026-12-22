FLAGS 				+= -DLIMEN_ENV_DREAMCAST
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
OBJS_DLL 			= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_DLL)) $(patsubst %.c,%.$(PREFIX).o,$(SRCS_DLL_C)) 
OBJS 				= $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_DLL)) $(patsubst %.c,%.$(PREFIX).o,$(SRCS_DLL_C)) $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS_EXT_DLL)) $(patsubst %.cpp,%.$(PREFIX).o,$(SRCS))
KOS_AR     			= $(KOS_CC_BASE)/bin/sh-elf-gcc-ar
KOS_RANLIB 			= $(KOS_CC_BASE)/bin/sh-elf-gcc-ranlib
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

$(EXT_EX_DLL): FLAGS += -DEXT_EXPORTS
$(EXT_EX_DLL): $(EX_DLL) $(OBJS_EXT_DLL)
	#cp $@ $(ENGINE_LIB_DIR)/$(PREFIX_PATH)/$(BASE_EXT_DLL)


./bin/dreamcast/romdisk.img:
	$(KOS_GENROMFS) -f ./bin/dreamcast/romdisk.img -d ./bin/dreamcast/romdisk/ -v

./bin/dreamcast/romdisk.o: ./bin/dreamcast/romdisk.img
	$(KOS_BASE)/utils/bin2o/bin2o ./bin/dreamcast/romdisk.img romdisk ./bin/dreamcast/romdisk.o

$(TARGET): $(OBJS) #./bin/dreamcast/romdisk.o
	$(CXX) $(FLAGS) $(INCS) -D_arch_dreamcast -D_arch_sub_pristine -Wall -fno-builtin -ml -Wl,-Ttext=0x8c010000 -T$(KOS_BASE)/utils/ldscripts/shlelf.xc -nostartfiles -nodefaultlibs $(KOS_LIB_PATHS) $(LIBS) -o $(TARGET) $(OBJS) $(KOS_KOS_INIT) -Wl,--start-group $(DEPS) -Wl,--end-group
	cp $(TARGET) $(TARGET).unstripped
	$(KOS_STRIP) --strip-debug $(TARGET) # (its function names kept: lucid's profile and crash reports name them; a disc loads only what is loaded)

.PHONY: dc-stage
dc-stage:
	rm -rf $(DC_STAGE)
	mkdir -p $(DC_STAGE)
	cd ./bin/data && find . \( $(foreach d,$(DC_STAGE_SKIP),-path $(d) -o) -false \) -prune -o -type f $(foreach e,$(DC_STAGE_EXCLUDE),! -name '$(e)') -print | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cd ./bin/data && { find ./scenes -maxdepth 1 -type f; find $(addprefix ./scenes/,$(DC_SCENES)) -type f $(foreach e,$(DC_STAGE_EXCLUDE),! -name '$(e)'); } | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cd ./bin/user && find ./cache -maxdepth 1 -type f \( $(foreach e,$(DC_STAGE_CACHE),-name '$(e)' -o) -false \) | xargs -r -d '\n' cp --parents -t ../dreamcast/stage
	cp -r ./bin/dreamcast/data/. $(DC_STAGE)/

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

gdi-release: dc-strip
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