ARCH 				= dreamcast
CDIR 				=
COMPILER 			= gcc
CC 					= $(KOS_CC)
CXX 				= $(KOS_CCPLUS)
# GLdc unless RENDERER=pvr (the engine's own PVR backend)
ifeq ($(RENDERER),)
	RENDERER 		= opengl
endif
OPTIMIZATIONS 		= -Os -ffunction-sections -fdata-sections -Wl,--gc-sections -fstrict-aliasing -ffast-math -fno-unroll-all-loops -fno-optimize-sibling-calls -fschedule-insns2 -fomit-frame-pointer -DLIMEN_NO_EXCEPTIONS -fno-exceptions -g -flto=auto -ffat-lto-objects # -Wl,-Map=engine.map -Wl,--cref -fno-unwind-tables -fno-asynchronous-unwind-tables
WARNINGS 			= -Wall -Wno-unknown-pragmas -Wno-unused-function -Wno-unused-variable -Wno-switch -Wno-reorder -Wno-sign-compare -Wno-unused-but-set-variable -Wno-ignored-attributes -Wno-narrowing -Wno-misleading-indentation -Wno-attributes -Wno-conversion-null
FLAGS 				+= $(KOS_CPPFLAGS) -m4-single -fdiagnostics-color=always 

TARGET_EXTENSION 	= .elf

# KOS
INCS 				:= $(KOS_INC_PATHS) -I$(KOS_CC_BASE)/sh-elf/include $(INCS)
LIBS 				:= $(KOS_LIB_PATHS) -L$(KOS_CC_BASE)/sh-elf/lib $(LIBS)
