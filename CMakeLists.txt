cmake_minimum_required(VERSION 3.25)
project(typechord VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Turns the data files into lists of numbers that are compiled in. #embed would
# do this, but only the newest compilers have it.
foreach(name vocab words)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS data/${name}.txt)
  file(READ data/${name}.txt hex HEX)
  string(REGEX REPLACE "(..)" "0x\\1," hex "${hex}")
  string(REGEX REPLACE "((0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,))" "\\1\n" hex "${hex}")
  file(CONFIGURE OUTPUT generated/${name}.inc CONTENT "${hex}\n" @ONLY)
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(platform src/platform/linux)
else()
  message(FATAL_ERROR "typechord does not support ${CMAKE_SYSTEM_NAME} yet")
endif()

# --- The portable part ---
add_library(core STATIC
  src/app.cpp
  src/config.cpp
  src/predictor.cpp
  src/presets.cpp
  src/privacy.cpp
  src/state.cpp
  src/synth.cpp
  src/theory.cpp
  src/tokenizer.cpp
  ${platform}/paths.cpp)
target_include_directories(core PUBLIC src PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_options(core PUBLIC -Wall -Wextra)

# --- Linux ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(LINUX REQUIRED IMPORTED_TARGET libevdev xkbcommon libudev json-c)
pkg_check_modules(LOGIN IMPORTED_TARGET libsystemd)
if(NOT LOGIN_FOUND) # distros without systemd
  pkg_check_modules(LOGIN REQUIRED IMPORTED_TARGET libelogind)
  set(elogind ON)
endif()
pkg_check_modules(X11 IMPORTED_TARGET x11)

add_library(desktop STATIC
  ${platform}/focus.cpp
  ${platform}/input.cpp
  ${platform}/keys.cpp
  ${platform}/lock.cpp
  ${platform}/prompts.cpp)
target_link_libraries(desktop PUBLIC core PkgConfig::LINUX PkgConfig::LOGIN)
if(elogind)
  target_compile_definitions(desktop PUBLIC TYPECHORD_ELOGIND)
endif()
if(X11_FOUND)
  target_link_libraries(desktop PUBLIC PkgConfig::X11)
  target_compile_definitions(desktop PUBLIC TYPECHORD_X11)
else()
  message(STATUS "libX11 not found: muted_apps will not work on X11 desktops")
endif()

# --- The program ---
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
  message(STATUS "SDL3 not found: downloading it and building its sound part")
  include(FetchContent)
  set(SDL_SHARED OFF)
  set(SDL_STATIC ON)
  set(SDL_UNIX_CONSOLE_BUILD ON)
  set(SDL_TEST_LIBRARY OFF)
  foreach(unused VIDEO RENDER GPU CAMERA JOYSTICK HAPTIC HIDAPI SENSOR POWER DIALOG)
    set(SDL_${unused} OFF)
  endforeach()
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW) # let SDL see the settings above
  FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG d9d5536704d585616d4db3c8ba3c4ff6fc2757e1) # release-3.4.8
  enable_language(C)
  FetchContent_GetProperties(SDL3)
  FetchContent_MakeAvailable(SDL3)
endif()

add_executable(typechord src/main.cpp src/audio.cpp ${platform}/daemon.cpp ${platform}/terminal.cpp)
target_link_libraries(typechord PRIVATE desktop SDL3::SDL3)
install(TARGETS typechord RUNTIME DESTINATION bin)
# Filled in while installing, because only then is the final folder known.
install(CODE "configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/${platform}/typechord.service.in\"
  \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/share/systemd/user/typechord.service\" @ONLY)")

# --- Tests ---
enable_testing()
add_executable(typechord_linux_tests tests/test_linux.cpp)
target_link_libraries(typechord_linux_tests PRIVATE desktop)
add_test(NAME linux COMMAND typechord_linux_tests)
add_executable(typechord_app_tests tests/test_app.cpp)
target_link_libraries(typechord_app_tests PRIVATE core)
add_test(NAME app COMMAND typechord_app_tests)
add_executable(typechord_synth_tests tests/test_synth.cpp)
target_link_libraries(typechord_synth_tests PRIVATE core)
foreach(part switching pluck bell music-box organ flute chip marimba kalimba guitar harpsichord
        strings choir brass glass)
  add_test(NAME synth-${part} COMMAND typechord_synth_tests ${part})
endforeach()
add_executable(typechord_tests tests/test_main.cpp)
target_link_libraries(typechord_tests PRIVATE core)
add_test(NAME guesses COMMAND typechord_tests guesses)
foreach(scale major-pentatonic major lydian mixolydian egyptian dorian kumoi
        minor-pentatonic blues minor harmonic-minor hirajoshi insen phrygian spanish)
  add_test(NAME ${scale}-low COMMAND typechord_tests ${scale} 0 5)
  add_test(NAME ${scale}-high COMMAND typechord_tests ${scale} 6 11)
endforeach()
