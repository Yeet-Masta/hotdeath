cmake_minimum_required(VERSION 3.24)
project(hotdeath VERSION 3.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(HOTDEATH_BUILD_GAME "Build the game (needs raylib)" ON)
option(HOTDEATH_BUILD_TESTS "Build the rules engine tests" ON)

find_package(Threads REQUIRED)

if(MSVC)
  set(HD_WARNINGS /W4 /permissive- /utf-8)
else()
  set(HD_WARNINGS -Wall -Wextra -Wno-missing-field-initializers)
endif()

# ── the rules engine (no graphics) ──────────────────────────────────────────
add_library(hotdeath_engine STATIC
  src/engine/types.cpp
  src/engine/messages.cpp
  src/engine/game.cpp
  src/engine/attacks.cpp
  src/engine/effects.cpp
  src/engine/ai.cpp
)
target_include_directories(hotdeath_engine PUBLIC src)
target_compile_options(hotdeath_engine PRIVATE ${HD_WARNINGS})
target_link_libraries(hotdeath_engine PUBLIC Threads::Threads)

if(HOTDEATH_BUILD_TESTS)
  enable_testing()
  add_executable(hotdeath_tests tests/engine_tests.cpp)
  target_compile_options(hotdeath_tests PRIVATE ${HD_WARNINGS})
  target_link_libraries(hotdeath_tests PRIVATE hotdeath_engine)
  add_test(NAME engine COMMAND hotdeath_tests)
endif()

if(NOT HOTDEATH_BUILD_GAME)
  return()
endif()

# ── raylib: an installed copy if there is one, otherwise fetched ────────────
find_package(raylib 5.5 QUIET)
if(NOT raylib_FOUND)
  include(FetchContent)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
  set(CUSTOMIZE_BUILD OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
    GIT_PROGRESS TRUE)
  FetchContent_MakeAvailable(raylib)
endif()

# ── embedded assets ─────────────────────────────────────────────────────────
set(HD_ASSET_DIR ${CMAKE_CURRENT_SOURCE_DIR}/assets)
file(GLOB HD_IMAGES RELATIVE ${HD_ASSET_DIR} CONFIGURE_DEPENDS ${HD_ASSET_DIR}/img/*.png)
set(HD_ASSETS cards.png DejaVuSans.ttf DejaVuSans-Bold.ttf ${HD_IMAGES})
set(HD_ASSET_PATHS "")
foreach(a IN LISTS HD_ASSETS)
  list(APPEND HD_ASSET_PATHS ${HD_ASSET_DIR}/${a})
endforeach()
list(JOIN HD_ASSETS "|" HD_ASSETS_ARG)
add_custom_command(
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp
  COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp
          -DBASE=${HD_ASSET_DIR} "-DFILES=${HD_ASSETS_ARG}"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
  DEPENDS ${HD_ASSET_PATHS} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
  COMMENT "Embedding game assets"
  VERBATIM)

# ── the game ────────────────────────────────────────────────────────────────
add_executable(hotdeath
  src/app/main.cpp
  src/app/app.cpp
  src/app/screens.cpp
  src/app/table.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp
)
if(WIN32)
  target_sources(hotdeath PRIVATE src/app/hotdeath.rc)
  set_target_properties(hotdeath PROPERTIES WIN32_EXECUTABLE TRUE)
  if(MSVC)
    target_link_options(hotdeath PRIVATE /ENTRY:mainCRTStartup)
  endif()
endif()
target_include_directories(hotdeath PRIVATE src/app)
target_compile_options(hotdeath PRIVATE ${HD_WARNINGS})
target_link_libraries(hotdeath PRIVATE hotdeath_engine raylib)
if(MINGW)
  # One self-contained .exe: no libstdc++/libgcc/winpthread DLLs to ship.
  target_link_options(hotdeath PRIVATE -static)
endif()
