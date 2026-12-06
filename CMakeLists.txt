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
    option(DM_LIFTED_O2 "Compile lifted x86 chunks with -O2 -fno-strict-aliasing" OFF)
    if(DM_LIFTED_O2)
        target_compile_options(dm_lifted PRIVATE -O2 -fno-strict-aliasing -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
    else()
        target_compile_options(dm_lifted PRIVATE -O1 -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
    endif()
else()
    # -O2 -fno-strict-aliasing -march=native gives 2-3x faster level loading & in-game FPS
    target_compile_options(dm_lifted PRIVATE -O2 -fno-strict-aliasing -march=native -Wno-unused-label -Wno-unused-variable -Wno-unused-parameter)
endif()

set(RECOMP_RUNTIME_SOURCES
    runtime/main.c
    runtime/recomp_runtime.c
    runtime/recomp_win32.c
    runtime/recomp_win32_sc.c
    runtime/recomp_com.c
    runtime/recomp_dm_shims.c
    runtime/recomp_dm_steam.c
    runtime/d3d9/sc2_host_bridge.c
    runtime/d3d9/sc2_d3d9.c
    runtime/d3d9/sc2_d3d9v.c
    runtime/d3d9/sc2_spv_pack.c
    runtime/d3d9/sc2_attentes.c
)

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

target_include_directories(dark_messiah_recomp PRIVATE ${SDL2_INCLUDE_DIRS} ${VULKAN_INCLUDE_DIRS})
target_link_libraries(dark_messiah_recomp PRIVATE dm_lifted ${SDL2_LIBRARIES} ${VULKAN_LIBRARIES} m pthread dl)
