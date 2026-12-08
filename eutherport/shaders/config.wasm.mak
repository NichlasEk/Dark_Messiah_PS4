# Emscripten single-threaded libpsbc build.
DESTDIR=/usr/local
BINDIR=/bin

# Path to opengnm headers (for GnmShaderFileHeader, GnmVsShader, etc.)
OPENGNM_INCLUDE?=../opengnm/include

SHARED_FLAGS=\
	-Iinclude/ \
	-Ilibpsbc/ \
	-I$(OPENGNM_INCLUDE) \
	-I../Vulkan-Headers/include \
	-Isrc/ \
	-Isrc/amd \
	-Isrc/amd/common \
	-Isrc/amd/common/nir \
	-Isrc/amd/compiler \
	-Isrc/amd/vulkan \
	-Isrc/amd/vulkan/nir \
	-Isrc/vulkan/runtime \
	-Isrc/vulkan/runtime/bvh \
	-Isrc/vulkan/util \
	-Isrc/compiler \
	-Isrc/compiler/nir \
	-Isrc/compiler/spirv \
	-Isrc/gallium/include \
	-Isrc/mesa \
	-Isrc/mesa/main \
	-Isrc/util \
	-Icmd/psbc \
	-Iinclude/mesa \
	-D_XOPEN_SOURCE=500 \
	-DUTIL_ARCH_LITTLE_ENDIAN=1 \
	-DUTIL_ARCH_BIG_ENDIAN=0 \
	-DHAVE_STRUCT_TIMESPEC=1 \
	-DHAVE_PTHREAD=1 -DBLAKE3_NO_SSE2 -DBLAKE3_NO_SSE41 -DBLAKE3_NO_AVX2 -DBLAKE3_NO_AVX512 -DBLAKE3_USE_NEON=0


CC=$(EMSDK)/upstream/emscripten/emcc
CXX=$(EMSDK)/upstream/emscripten/em++
LD=$(EMSDK)/upstream/emscripten/em++
AR=$(EMSDK)/upstream/emscripten/emar
PYTHON=python3
CFLAGS=-std=gnu11 -O2 $(SHARED_FLAGS) -D_GNU_SOURCE -DHAVE_SYSCONF=1
CXXFLAGS=-std=c++17 -O2 $(SHARED_FLAGS) -D_GNU_SOURCE -DHAVE_SYSCONF=1
CFLAGS+=-DBLAKE3_NO_SSE2 -DBLAKE3_NO_SSE41 -DBLAKE3_NO_AVX2 -DBLAKE3_NO_AVX512 -DBLAKE3_USE_NEON=0
LDFLAGS=-lm -sMODULARIZE=1 -sEXPORT_NAME=createPsbc -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=8388608 -sFORCE_FILESYSTEM=1 -sEXPORTED_RUNTIME_METHODS=FS,callMain -sINVOKE_RUN=0 -sEXIT_RUNTIME=0
