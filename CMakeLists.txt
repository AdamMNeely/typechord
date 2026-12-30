cmake_minimum_required(VERSION 3.25)
project(typechord CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON) # data files are compiled in with #embed (GCC 15+)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(SDL3 REQUIRED CONFIG)
find_package(PkgConfig REQUIRED)
pkg_check_modules(DESKTOP REQUIRED IMPORTED_TARGET
  libevdev xkbcommon libudev libsystemd json-c)

add_library(core STATIC
  src/tokenizer.cpp
  src/predictor.cpp
  src/theory.cpp
  src/state.cpp
  src/config.cpp
  src/privacy.cpp
  src/presets.cpp
  src/synth.cpp)
target_include_directories(core PUBLIC src)
target_compile_options(core PUBLIC -Wall -Wextra)

add_library(desktop STATIC src/keys.cpp src/input.cpp src/desktop.cpp)
target_link_libraries(desktop PUBLIC core PkgConfig::DESKTOP)

add_executable(typechord src/main.cpp src/daemon.cpp src/audio.cpp)
target_link_libraries(typechord PRIVATE desktop SDL3::SDL3)
install(TARGETS typechord RUNTIME DESTINATION bin)
install(FILES typechord.service DESTINATION share/systemd/user)

enable_testing()
add_executable(typechord_desktop_tests tests/test_desktop.cpp)
target_link_libraries(typechord_desktop_tests PRIVATE desktop)
add_test(NAME desktop COMMAND typechord_desktop_tests)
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
