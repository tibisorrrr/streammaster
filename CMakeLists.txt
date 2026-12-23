cmake_minimum_required(VERSION 3.22)

# Link the Visual C++ runtime statically so the plugin loads even if the user has no matching VC++ Redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(StreamMaster VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find the sources wherever they are (Source/ folder or all files in the repository root).
file(GLOB_RECURSE SM_CPP RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE SM_HDR RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS "*.h")
list(FILTER SM_CPP EXCLUDE REGEX "^(build|cmake-build[^/]*|_deps|\\.git|\\.github)/")
list(FILTER SM_HDR EXCLUDE REGEX "^(build|cmake-build[^/]*|_deps|\\.git|\\.github)/")
set(SM_TEST_SRC ${SM_CPP})
list(FILTER SM_TEST_SRC INCLUDE REGEX "Tests\\.cpp$")
set(SM_PLUGIN_SRC ${SM_CPP})
list(FILTER SM_PLUGIN_SRC EXCLUDE REGEX "Tests\\.cpp$")
set(SM_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}")
foreach(h IN LISTS SM_HDR)
  get_filename_component(d "${h}" DIRECTORY)
  list(APPEND SM_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/${d}")
endforeach()
list(REMOVE_DUPLICATES SM_INCLUDE_DIRS)

list(LENGTH SM_PLUGIN_SRC SM_N)
if(NOT SM_N EQUAL 2)
  message(FATAL_ERROR "Expected PluginProcessor.cpp and PluginEditor.cpp but found: ${SM_PLUGIN_SRC}")
endif()

include(FetchContent)
FetchContent_Declare(
  JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.4
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(StreamMaster
  COMPANY_NAME "BeatTools"
  PLUGIN_MANUFACTURER_CODE Beat
  PLUGIN_CODE Smst
  FORMATS VST3 Standalone
  PRODUCT_NAME "StreamMaster"
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Fx Dynamics)

target_sources(StreamMaster PRIVATE ${SM_PLUGIN_SRC})
target_include_directories(StreamMaster PRIVATE ${SM_INCLUDE_DIRS})
target_compile_definitions(StreamMaster PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(StreamMaster
  PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Tests
enable_testing()
foreach(t IN LISTS SM_TEST_SRC)
  get_filename_component(tname "${t}" NAME_WE)
  add_executable(${tname} "${t}")
  target_include_directories(${tname} PRIVATE ${SM_INCLUDE_DIRS})
  if(tname STREQUAL "ChainTests")
    target_link_libraries(${tname} PRIVATE juce::juce_dsp juce::juce_recommended_config_flags)
  endif()
  add_test(NAME ${tname} COMMAND ${tname})
endforeach()
