cmake_minimum_required(VERSION 3.20)
project(pixelwar_core LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build godot-cpp (target_debug or template_release)
set(GODOTCPP_TARGET "template_debug" CACHE STRING "Godot-cpp target")
set(GODOTCPP_PRECISION "single" CACHE STRING "Float precision")
add_subdirectory(thirdparty/godot-cpp EXCLUDE_FROM_ALL)

# Build vendored ENet 1.3.18 static library
set(ENET_SOURCES
    thirdparty/enet/callbacks.c
    thirdparty/enet/compress.c
    thirdparty/enet/host.c
    thirdparty/enet/list.c
    thirdparty/enet/packet.c
    thirdparty/enet/peer.c
    thirdparty/enet/protocol.c
)
if(WIN32)
    list(APPEND ENET_SOURCES thirdparty/enet/win32.c)
else()
    list(APPEND ENET_SOURCES thirdparty/enet/unix.c)
endif()

add_library(enet_static STATIC ${ENET_SOURCES})
target_include_directories(enet_static PUBLIC thirdparty/enet/include)
if(WIN32)
    target_compile_definitions(enet_static PRIVATE _WINSOCK_DEPRECATED_NO_WARNINGS WIN32_LEAN_AND_MEAN)
    target_link_libraries(enet_static PUBLIC ws2_32 winmm)
endif()

# Pixel-War C++20 GDExtension library
set(PIXELWAR_SOURCES
    src/register_types.cpp
    src/discord_rpc.cpp
    src/radmin_network.cpp
    src/enet_transport.cpp
    src/world_sim.cpp
    src/tactical_renderer.cpp
    src/geo_economy_catalog.cpp
    src/geo_economy_sim.cpp
    src/geo_diplomacy_sim.cpp
    src/weather_war_sim.cpp
    src/mp_sync.cpp
)

add_library(pixelwar_core SHARED ${PIXELWAR_SOURCES})
target_include_directories(pixelwar_core PRIVATE src thirdparty/enet/include)
target_link_libraries(pixelwar_core PRIVATE godot::cpp enet_static)

if(WIN32)
    target_compile_definitions(pixelwar_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(pixelwar_core PRIVATE ws2_32 iphlpapi winmm shell32)
    if(MSVC)
        if(GODOTCPP_TARGET STREQUAL "template_release")
            target_compile_definitions(pixelwar_core PRIVATE NDEBUG)
            target_compile_options(pixelwar_core PRIVATE /std:c++20 /O2 /Ob2 /Oi /Ot /Gy /GL /bigobj /utf-8 /EHsc)
            target_link_options(pixelwar_core PRIVATE /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO)
        else()
            target_compile_options(pixelwar_core PRIVATE /std:c++20 /O2 /bigobj /utf-8 /EHsc)
        endif()
    else()
        if(GODOTCPP_TARGET STREQUAL "template_release")
            target_compile_definitions(pixelwar_core PRIVATE NDEBUG)
            target_compile_options(pixelwar_core PRIVATE -std=c++20 -O3 -flto=8 -finput-charset=UTF-8 -fexec-charset=UTF-8)
            target_link_options(pixelwar_core PRIVATE -flto=8 -static -static-libgcc -static-libstdc++)
        else()
            target_compile_options(pixelwar_core PRIVATE -std=c++20 -O2 -finput-charset=UTF-8 -fexec-charset=UTF-8)
            target_link_options(pixelwar_core PRIVATE -static -static-libgcc -static-libstdc++)
        endif()
    endif()
elseif(UNIX)
    if(GODOTCPP_TARGET STREQUAL "template_release")
        target_compile_definitions(pixelwar_core PRIVATE NDEBUG)
        target_compile_options(pixelwar_core PRIVATE -std=c++20 -O3 -flto)
        target_link_options(pixelwar_core PRIVATE -flto)
    else()
        target_compile_options(pixelwar_core PRIVATE -std=c++20 -O2)
    endif()
endif()

set_target_properties(pixelwar_core PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "pixelwar_core.windows.${GODOTCPP_TARGET}.x86_64"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
)
