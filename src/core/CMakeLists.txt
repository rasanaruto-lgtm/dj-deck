cmake_minimum_required(VERSION 3.20)
project(dj_deck LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Two ways to point at SDL2:
#   * -DSDL2_PREFIX=/path/to/sdk   (expects include/SDL2 and lib)
#   * leave it empty to use pkg-config (libsdl2-dev / libsdl2-ttf-dev)
set(SDL2_PREFIX "" CACHE PATH "Prefix containing SDL2 (include/SDL2 and lib)")

if(SDL2_PREFIX)
  find_path(SDL2_INC SDL.h HINTS "${SDL2_PREFIX}/include/SDL2" NO_DEFAULT_PATH)
  find_library(SDL2_LIB NAMES SDL2 SDL2-2.0
    HINTS "${SDL2_PREFIX}/lib" NO_DEFAULT_PATH)
  find_path(TTF_INC SDL_ttf.h HINTS "${SDL2_PREFIX}/include/SDL2" NO_DEFAULT_PATH)
  find_library(TTF_LIB NAMES SDL2_ttf
    HINTS "${SDL2_PREFIX}/lib" NO_DEFAULT_PATH)
  if(NOT SDL2_INC OR NOT SDL2_LIB OR NOT TTF_INC OR NOT TTF_LIB)
    message(FATAL_ERROR "SDL2/SDL2_ttf not found under '${SDL2_PREFIX}'")
  endif()
  include_directories("${SDL2_INC}")
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  pkg_check_modules(SDL2TTF REQUIRED IMPORTED_TARGET SDL2_ttf)
  set(SDL2_LIB PkgConfig::SDL2)
  set(TTF_LIB PkgConfig::SDL2TTF)
endif()

# Beat detector lifted from brick-cdj (src/bpm.cpp); uses bundled kissfft.
set(BPM_CPP src/analyze/brickbpm/bpm.cpp)
set(BPM_C
  third_party/kissfft/kiss_fft.c
  third_party/kissfft/tools/kiss_fftr.c)
set_source_files_properties(${BPM_CPP} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(${BPM_C} PROPERTIES COMPILE_OPTIONS "-w")

add_executable(dj_deck
  src/main.cpp
  src/core/BreakPad.cpp
  src/core/Deck.cpp
  src/core/TimeStretcher.cpp
  third_party/rubberband/single/RubberBandSingle.cpp
  src/core/DubSiren.cpp
  src/core/Engine.cpp
  src/decode/AudioFile.cpp
  src/analyze/BrickBpm.cpp
  src/analyze/AnalysisCache.cpp
  ${BPM_CPP}
  ${BPM_C}
  src/sinks/SdlSink.cpp
  src/ui/TextRenderer.cpp
  src/ui/Font.cpp
  src/ui/Layout.cpp
  src/ui/View.cpp
  src/ui/App.cpp
)

target_include_directories(dj_deck PRIVATE
  src
  "${CMAKE_CURRENT_SOURCE_DIR}/src/analyze/brickbpm"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/kissfft"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/kissfft/tools")
target_compile_definitions(dj_deck PRIVATE SDL_MAIN_HANDLED kiss_fft_scalar=double SOUNDTOUCH_FLOAT_SAMPLES)
add_subdirectory(third_party/soundtouch EXCLUDE_FROM_ALL)
target_compile_options(SoundTouch PRIVATE -fno-tree-vectorize)
target_link_libraries(dj_deck PRIVATE SoundTouch)
target_include_directories(dj_deck PRIVATE third_party/soundtouch/include third_party/rubberband)
target_link_libraries(dj_deck PRIVATE "${SDL2_LIB}" "${TTF_LIB}")

# Ship the fonts next to the executable. Music is never copied: on a handheld it
# lives in the port folder and can be hundreds of MB.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
  add_custom_command(TARGET dj_deck POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:dj_deck>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
            "$<TARGET_FILE_DIR:dj_deck>/assets/fonts")
endif()

install(TARGETS dj_deck RUNTIME DESTINATION .)
install(DIRECTORY assets/fonts DESTINATION assets)
