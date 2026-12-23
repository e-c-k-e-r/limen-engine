ARCH 			= linux
CDIR 			=
CC 				= gcc
COMPILER 		= $(CC)
CXX 			= g++
OPTIMIZATIONS 	= -O3 -fstrict-aliasing -DLIMEN_NO_EXCEPTIONS
WARNINGS 		= -Wall -Wno-attributes -Wno-dangling-reference -Wno-unknown-pragmas -Wno-unused-function -Wno-unused-variable -Wno-switch -Wno-reorder -Wno-sign-compare -Wno-unused-but-set-variable -Wno-ignored-attributes -Wno-narrowing -Wno-misleading-indentation
FLAGS 			+= -fdiagnostics-color=always
# templates' static members and inline functions' statics bind as plain globals: a GNU_UNIQUE one keeps dlclose from unloading an addon
FLAGS 			+= -fno-gnu-unique

TARGET_EXTENSION 		= 
DLIB_EXTENSION 			= .so
SLIB_EXTENSION 			= 