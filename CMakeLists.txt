cmake_minimum_required(VERSION 3.16)
project(dark_messiah_recomp C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

file(GLOB RECOMP_CHUNKS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generated/chunk_*.c")

add_library(dm_lifted STATIC
    generated/dispatch.c
    ${RECOMP_CHUNKS}
)

target_include_directories(dm_lifted PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
    "${CMAKE_CURRENT_SOURCE_DIR}/generated"
)

if(CMAKE_CROSSCOMPILING)
    option(DM_LIFTED_O2 "Compile lifted x86 chunks with -O2 -fno-strict-aliasing -march=btver2" ON)
    if(DM_LIFTED_O2)
        target_compile_options(dm_lifted PRIVATE -O2 -fno-strict-aliasing -march=btver2 -DSC2_PS4_NONVOLATILE_MEM -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
    else()
        target_compile_options(dm_lifted PRIVATE -O1 -march=btver2 -DSC2_PS4_NONVOLATILE_MEM -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
    endif()
else()
    # -O2 -fno-strict-aliasing -march=native gives 2-3x faster level loading & in-game FPS
    target_compile_options(dm_lifted PRIVATE -O2 -fno-strict-aliasing -march=native -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
endif()

set(RECOMP_RUNTIME_SOURCES
    runtime/main.c
    runtime/dm_load_profile.c
    runtime/dm_image_workers.c
    runtime/dm_ui_state.c
    runtime/recomp_runtime.c
    runtime/recomp_win32.c
    runtime/recomp_win32_sc.c
    runtime/recomp_com.c
    runtime/recomp_dm_shims.c
    runtime/recomp_dm_steam.c
    runtime/recomp_bink.c
    runtime/d3d9/sc2_host_bridge.c
    runtime/d3d9/sc2_d3d9.c
    runtime/d3d9/sc2_d3d9v.c
    runtime/d3d9/sc2_spv_pack.c
    runtime/d3d9/sc2_attentes.c
)

if(CMAKE_CROSSCOMPILING)
    set(PS4_STACK "/home/nichlas/ScummVM-PS4/.tools/opengnm-stack" CACHE PATH "OpenGNM + vulkan-ps4 stack path")

    add_executable(dark_messiah_recomp
        ${RECOMP_RUNTIME_SOURCES}
        hal/hal_ps4_vk.c
        hal/ps4_shader_cache.c
    )

    # Patch individual vulkan-ps4 driver objects locally, keeping the shared SDK intact.
    foreach(unit IN ITEMS descriptor command pipeline)
        set(driver_source "${PS4_STACK}/vulkan-ps4/src/vk_ps4_${unit}.c")
        set(driver_patch "${CMAKE_CURRENT_SOURCE_DIR}/tools/ps4-${unit}.patch")
        set(driver_local "${CMAKE_CURRENT_BINARY_DIR}/vk_ps4_${unit}.c")
        add_custom_command(OUTPUT "${driver_local}"
            COMMAND patch --batch --fuzz=0 -o "${driver_local}" "${driver_source}" -i "${driver_patch}"
            DEPENDS "${driver_source}" "${driver_patch}" VERBATIM)
        target_sources(dark_messiah_recomp PRIVATE "${driver_local}")
        set_source_files_properties("${driver_local}" PROPERTIES
            COMPILE_DEFINITIONS "VK_USE_PLATFORM_PS4;VK_PS4_HAVE_PSBC=1"
            INCLUDE_DIRECTORIES "${PS4_STACK}/vulkan-ps4/include;${PS4_STACK}/vulkan-ps4/src;${PS4_STACK}/opengnm/include;${PS4_STACK}/opengnm-psbc/libpsbc;${PS4_STACK}/opengnm-psbc/include")
    endforeach()

    set_source_files_properties(hal/ps4_shader_cache.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS4_STACK}/opengnm-psbc/libpsbc")

    target_include_directories(dark_messiah_recomp PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime/d3d9"
        "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        "${CMAKE_CURRENT_SOURCE_DIR}/generated"
        "${CMAKE_CURRENT_BINARY_DIR}"
        "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-bink/include"
        "${PS4_STACK}/Vulkan-Headers/include"
    )

    target_compile_options(dark_messiah_recomp PRIVATE -O3 -march=btver2 -DSC2_PS4_NONVOLATILE_MEM -ffunction-sections -fdata-sections -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)

    target_link_options(dark_messiah_recomp PRIVATE
        -fuse-ld=lld
        -nostdlib
        "-Wl,-pie,--gc-sections,--eh-frame-hdr,-z,max-page-size=0x4000"
        "-Wl,--wrap=pthread_mutex_init,--wrap=pthread_mutex_lock,--wrap=pthread_mutex_trylock,--wrap=pthread_mutex_unlock,--wrap=pthread_mutexattr_init,--wrap=pthread_mutexattr_settype,--wrap=pthread_mutexattr_destroy,--wrap=pthread_cond_init,--wrap=pthread_condattr_init,--wrap=pthread_condattr_setclock,--wrap=pthread_condattr_destroy,--wrap=pthread_once,--wrap=vk_ps4_log,--wrap=vk_ps4_log_raw"
        "-Wl,--wrap=psbc_compile_shader"
        "-Wl,--script=${OO_PS4_TOOLCHAIN}/link.x"
        "-L${OO_PS4_TOOLCHAIN}/lib"
        "${OO_PS4_TOOLCHAIN}/lib/crt1.o"
    )

    target_link_libraries(dark_messiah_recomp PRIVATE
        dm_lifted
        "${PS4_STACK}/vulkan-ps4/libvulkan_ps4.a"
        "${PS4_STACK}/opengnm/libopengnm.a"
        "${PS4_STACK}/opengnm-psbc/libpsbc.orbis.a"
        "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-bink/lib/libavformat.a"
        "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-bink/lib/libavcodec.a"
        "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-bink/lib/libavutil.a"
        SceGnmDriver
        SceVideoOut
        SceAudioOut
        ScePad
        SceUserService
        SceSystemService
        c++ c++abi m c kernel
    )

    set_target_properties(dark_messiah_recomp PROPERTIES SUFFIX ".elf")
else()
    add_executable(dark_messiah_recomp
        ${RECOMP_RUNTIME_SOURCES}
        hal/hal_wayland.c
    )

    target_include_directories(dark_messiah_recomp PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime/d3d9"
        "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        "${CMAKE_CURRENT_SOURCE_DIR}/generated"
    )

    target_compile_options(dark_messiah_recomp PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare -Wno-missing-field-initializers)

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED sdl2)
    pkg_check_modules(VULKAN REQUIRED vulkan)
    pkg_check_modules(FFMPEG REQUIRED libavformat libavcodec libavutil)

    target_include_directories(dark_messiah_recomp PRIVATE ${SDL2_INCLUDE_DIRS} ${VULKAN_INCLUDE_DIRS} ${FFMPEG_INCLUDE_DIRS})
    target_link_libraries(dark_messiah_recomp PRIVATE dm_lifted ${SDL2_LIBRARIES} ${VULKAN_LIBRARIES} ${FFMPEG_LIBRARIES} m pthread dl)
endif()

option(DM_LOAD_PROFILE_DEFAULT "Enable loading diagnostics by default in this build" OFF)
if(DM_LOAD_PROFILE_DEFAULT)
    target_compile_definitions(dark_messiah_recomp PRIVATE DM_LOAD_PROFILE_DEFAULT=1)
endif()
