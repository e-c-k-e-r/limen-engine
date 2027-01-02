INCS += -I./dep/include/stb/ -I./dep/include/nlohmann/

ifneq (,$(findstring LIMEN_DEV_ENV,$(FLAGS)))
	FLAGS 				+= -DLIMEN_USE_AUDIO_ENCODER
endif

ifneq (,$(findstring ffx:sdk,$(REQ_DEPS)))
	ifneq (,$(findstring vulkan,$(REQ_DEPS)))
		ifneq (,$(findstring gcc,$(CC)))
			FLAGS += -DLIMEN_USE_FFX_SDK=3
			DEPS  := -lffx_fsr3_x64 -lffx_fsr2_x64 -lffx_fsr3upscaler_x64 -lffx_frameinterpolation_x64 -lffx_opticalflow_x64 -lffx_backend_vk_x64 -lamd_fidelityfx_vk $(DEPS)
		endif
	endif
endif

ifneq (,$(findstring vulkan,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_VULKAN
	DEPS  += -lspirv-cross-core -lspirv-cross-cpp
	INCS  += -I$(VULKAN_SDK_PATH)/include
	LIBS  += -L$(VULKAN_SDK_PATH)/Lib
endif

ifneq (,$(findstring opengl,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_OPENGL -DLIMEN_USE_OPENGL_FIXED_FUNCTION
	ifeq (,$(findstring gldc,$(REQ_DEPS)))
		FLAGS += -DLIMEN_USE_GLEW
	endif
endif

# the PVR backend: the Dreamcast's own; on the PC it draws through its software reference
ifneq (,$(findstring pvr,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_PVR
endif

ifneq (,$(findstring fmt,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_FMT
	# (Linux and the Dreamcast compile the vendored fmt once, dep/src/fmt; Windows links its own)
	ifneq (,$(findstring win64,$(ARCH)))
		DEPS += -lfmt
	endif
endif

ifneq (,$(findstring ffx:fsr,$(REQ_DEPS)))
	ifneq (,$(findstring vulkan,$(REQ_DEPS)))
		FLAGS += -DLIMEN_USE_FFX_FSR
		DEPS  += -lffx_fsr2_api_ -lffx_fsr2_api_vk_
	endif
endif

ifneq (,$(findstring imgui,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_IMGUI
	INCS  += -I./dep/include/imgui/ -I./dep/include/imgui/backends
endif

ifneq (,$(findstring cpptrace,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_CPPTRACE
	DEPS  += -lcpptrace
endif

ifneq (,$(findstring json,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_JSON
	ifneq (,$(findstring nlohmann,$(REQ_DEPS)))
		FLAGS += -DLIMEN_JSON_USE_NLOHMANN
	endif
endif

ifneq (,$(findstring gltf,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_GLTF
endif

ifneq (,$(findstring dc:texconv,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_DC_TEXCONV
endif

ifneq (,$(findstring openal,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_OPENAL -DLIMEN_USE_ALUT
	ifeq (,$(findstring dreamcast,$(ARCH)))
		DEPS += -lopenal -lalut
	endif
endif

ifneq (,$(findstring ogg,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_VORBIS
	ifeq (,$(findstring dreamcast,$(ARCH)))
		DEPS += -lvorbis -lvorbisfile -logg
	endif
	ifneq (,$(findstring LIMEN_DEV_ENV,$(FLAGS)))
		FLAGS += -DLIMEN_USE_VORBIS_ENCODER
		DEPS += -lvorbisenc
	endif
endif

ifneq (,$(findstring wav,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_WAV
	ifneq (,$(findstring LIMEN_DEV_ENV,$(FLAGS)))
		FLAGS += -DLIMEN_USE_WAV_ENCODER
	endif
endif

ifneq (,$(findstring mp3,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_MP3
endif

ifneq (,$(findstring pcm,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_PCM
endif

ifneq (,$(findstring adp,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_ADP
	ifneq (,$(findstring LIMEN_DEV_ENV,$(FLAGS)))
		FLAGS += -DLIMEN_USE_ADP_ENCODER
	endif
endif

ifneq (,$(findstring zlib,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_ZLIB
	DEPS  += -lz
endif

ifneq (,$(findstring freetype,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_FREETYPE
	DEPS  += -lfreetype -lbz2
endif

ifneq (,$(findstring ttf,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_TRUETYPE
endif

ifneq (,$(findstring curl,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_CURL
	DEPS  += -lcurl
endif

ifneq (,$(findstring openvr,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_OPENVR -DUSE_OPENVR_MINGW
	DEPS  += -lopenvr_api
endif

ifneq (,$(findstring lua,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_LUA
	ifneq (,$(findstring luajit,$(REQ_DEPS)))
		FLAGS += -DLIMEN_USE_LUAJIT
		DEPS  += -lluajit-5.1
	endif
endif

ifneq (,$(findstring simd,$(REQ_DEPS)))
	ifeq (,$(findstring dreamcast,$(ARCH)))
		FLAGS += -DLIMEN_USE_SIMD
	endif
endif

ifneq (,$(findstring meshoptimizer,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_MESHOPT
	DEPS  += -lmeshoptimizer
endif

ifneq (,$(findstring xatlas,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_XATLAS
endif

ifneq (,$(findstring ctti,$(REQ_DEPS)))
	FLAGS += -DLIMEN_CTTI -fno-rtti
else
	FLAGS += -DLIMEN_RTTI -rtti
endif

ifneq (,$(findstring toml,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_TOML
endif

ifneq (,$(findstring vall_e,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_VALL_E
	INCS  += -I./dep/include/vall_e.cpp/
	DEPS  += -lvall_e
endif

ifneq (,$(findstring volta,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_VOLTA
	DEPS  += -lvolta
endif

ifneq (,$(findstring draco,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_DRACO
	DEPS  += -ldraco
endif

ifneq (,$(findstring ultralight-ux,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_ULTRALIGHT_UX
	DEPS  += -lUltralight -lUltralightCore -lWebCore -lAppCore
endif

ifneq (,$(findstring discord,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_DISCORD
	DEPS  += -ldiscord_game_sdk
endif

ifneq (,$(findstring ncurses,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_NCURSES
	DEPS  += -lncursesw
endif

ifneq (,$(findstring png,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_PNG
	DEPS  += -lpng
endif

ifneq (,$(findstring lz4,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_LZ4
	DEPS  += -llz4
endif

ifneq (,$(findstring xz,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_XZ -DLIMEN_USE_LZMA
	DEPS  += -lxz -llzma
endif

ifneq (,$(findstring valve,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_VALVE
endif

ifneq (,$(findstring lgs,$(REQ_DEPS)))
	FLAGS += -DLIMEN_USE_LGS
endif