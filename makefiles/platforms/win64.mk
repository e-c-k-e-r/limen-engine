FLAGS 				+= -DLIMEN_DEV_ENV

ifneq (,$(findstring LIMEN_DEV_ENV,$(FLAGS)))
	REQ_DEPS 			+= meshoptimizer toml xatlas curl dc:texconv ffx:sdk openvr valve lgs # vall_e cpptrace # ncurses draco discord ultralight-ux
	FLAGS 				+= -march=native -g # -flto # -g
	# libvolta only when it's been dropped in: libvolta.dll.a in engine/lib/win64/, volta.dll in bin/exe/lib/win64/ (built in MSYS2 MINGW64: ~/Programs/volta-engine docs/LIBRARY.md "Windows")
	ifneq (,$(wildcard ./engine/lib/win64/libvolta.dll.a))
		REQ_DEPS 		+= volta
	endif
endif

REQ_DEPS 			+= $(if $(RENDERER),$(RENDERER),vulkan opengl pvr) json:nlohmann zlib lz4 luajit simd ctti gltf imgui fmt ttf openal ogg wav mp3 adp pcm
FLAGS 				+= -DLIMEN_ENV_WINDOWS -DLIMEN_ENV_WIN64 -DWIN32_LEAN_AND_MEAN
DEPS 				+= -lgdi32 -ldwmapi -lws2_32 # ws2_32: the io::socket winsock backend
LINKS 				+= #-Wl,-subsystem,windows
# an addon's DLL resolves all it calls as it links: what the engine's headers inline of a library (fmt's) from the libraries the engine links
ADDON_DEPS 			= $(DEPS)
INCS 				:= -I./dep/master/include $(INCS)

# Vulkan Paths
VULKAN_SDK_PATH		?= /opt/vulkan/
SLANGC 				?= /opt/slang/bin/slangc
SPV_OPTIMIZER 		?= $(VULKAN_SDK_PATH)/Bin/spirv-opt
SPV_LINTER 			?= $(VULKAN_SDK_PATH)/Bin/spirv-lint

# Dependency Overrides
ifneq (,$(findstring vulkan,$(REQ_DEPS)))
	DEPS 			+= -lvulkan-1
endif

ifneq (,$(findstring opengl,$(REQ_DEPS)))
	ifeq (,$(findstring gldc,$(REQ_DEPS)))
		DEPS 		+= -lglew32 -lopengl32 -lglu32
	endif
endif

ifneq (,$(findstring luajit,$(REQ_DEPS)))
	ifneq (,$(findstring clang,$(CC)))
		INCS 		+= -I/clang64/include/luajit-2.1
	else
		INCS 		+= -I/mingw64/include/luajit-2.1
	endif
endif

# Target Compilation Overrides
$(EX_DLL): FLAGS += -DLIMEN_EXPORTS
OBJCOPY 			?= objcopy
$(EX_DLL): $(OBJS_DLL)
	$(CXX) $(FLAGS) -shared -o $(EX_DLL) -Wl,--out-implib=$(IM_DLL)$(SLIB_EXTENSION) $(OBJS_DLL) $(LIBS) $(INCS) $(LINKS)
	# the debug info beside it (gdb and addr2line find it by the link): with it inside, the DLL is past 2 GB, which Windows does not load
	$(if $(filter -g,$(FLAGS)),$(OBJCOPY) --only-keep-debug $(EX_DLL) $(EX_DLL).debug && $(OBJCOPY) --strip-debug --add-gnu-debuglink=$(EX_DLL).debug $(EX_DLL))
	@echo -n $(ARCH) > "./bin/exe/default/arch"
	@echo -n $(CC) > "./bin/exe/default/cc"
	$(if $(RENDERER),@echo -n $(RENDERER) > "./bin/exe/default/renderer")

