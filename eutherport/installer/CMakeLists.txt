cmake_minimum_required(VERSION 3.20)
project(DarkMessiahEutherPort LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(ORBIS_PROVISIONER_BUILD_TESTS OFF CACHE BOOL "")
set(ORBIS_PROVISIONER_BUILD_HARNESS OFF CACHE BOOL "")

add_subdirectory("${EUTHERPORT_ROOT}" provisioner EXCLUDE_FROM_ALL)

# Use the upstream presentation and font code with Dark Messiah's own scene.
set(renderer "${EUTHERPORT_ROOT}/src/cracktro_ui.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${renderer}")
file(READ "${renderer}" renderer_source)
string(FIND "${renderer_source}" "void CracktroUi::DrawFrameToBuffer(" first)
string(FIND "${renderer_source}" "bool CracktroUi::RenderFrame(" last)
if(first LESS 0 OR last LESS_EQUAL first)
    message(FATAL_ERROR "Unsupported EutherPort framebuffer renderer")
endif()
string(SUBSTRING "${renderer_source}" 0 ${first} before_scene)
string(SUBSTRING "${renderer_source}" ${last} -1 after_scene)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tv.cpp"
     "${before_scene}#include \"scene.inc\"\n${after_scene}")

add_executable(darkmessiah_installer
    "${CMAKE_CURRENT_BINARY_DIR}/tv.cpp"
    main.cpp
    game_package.cpp
    "${EUTHERPORT_ROOT}/worms/mdns.cpp"
)
target_include_directories(darkmessiah_installer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${EUTHERPORT_ROOT}/src"
    "${EUTHERPORT_ROOT}/worms"
)
target_compile_options(darkmessiah_installer PRIVATE -maes -msse4.1)
target_link_libraries(darkmessiah_installer PRIVATE OrbisRecompProvisioner)

if(ORBIS)
    target_link_libraries(darkmessiah_installer PRIVATE SceSystemService --gc-sections)
    orbis_add_eboot(darkmessiah_installer "${CMAKE_BINARY_DIR}/app")
else()
    add_executable(darkmessiah_preview "${CMAKE_CURRENT_BINARY_DIR}/tv.cpp" preview.cpp)
    target_include_directories(darkmessiah_preview PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${EUTHERPORT_ROOT}/src")
    target_link_libraries(darkmessiah_preview PRIVATE OrbisRecompProvisioner)
endif()
