cmake_minimum_required(VERSION 3.22)
if(CMAKE_HOST_APPLE)
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "Supported Mac architecture")
    set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS version")
endif()
project(YodoVocalSplitEditor VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CTest)
include(FetchContent)
set(JUCE_PATH "" CACHE PATH "Optional JUCE 8.0.12 checkout")
if(JUCE_PATH)
    add_subdirectory("${JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 29396c22c93392d6738e021b83196283d6e4d850 GIT_SHALLOW FALSE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(YodoVocalSplitEditor
    COMPANY_NAME "Doornenbal Audio"
    BUNDLE_ID "nl.doornenbal.yodovocalspliteditor"
    PLUGIN_MANUFACTURER_CODE Jdau
    PLUGIN_CODE YvSe
    FORMATS VST3
    PRODUCT_NAME "YODO Vocal Split Editor"
    IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE VST3_CATEGORIES Fx
    COPY_PLUGIN_AFTER_BUILD FALSE)
juce_generate_juce_header(YodoVocalSplitEditor)
target_sources(YodoVocalSplitEditor PRIVATE
    Source/Processor.cpp Source/Editor.cpp Source/ReaperTrack.cpp Source/VocalDetector.cpp)
target_include_directories(YodoVocalSplitEditor PRIVATE "${JUCE_MODULES_DIR}/juce_audio_processors_headless/format_types/VST3_SDK")
target_compile_definitions(YodoVocalSplitEditor PUBLIC
    DONT_SET_USING_JUCE_NAMESPACE=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(YodoVocalSplitEditor PRIVATE juce::juce_audio_processors PUBLIC juce::juce_recommended_config_flags)

if(BUILD_TESTING)
    add_executable(vocal_detector_tests tests/VocalDetectorTests.cpp Source/VocalDetector.cpp)
    target_include_directories(vocal_detector_tests PRIVATE Source)
    add_test(NAME vocal_detector COMMAND vocal_detector_tests)
    add_executable(reaper_track_tests tests/ReaperTrackTests.cpp)
    target_include_directories(reaper_track_tests PRIVATE Source "${JUCE_MODULES_DIR}"
        "${JUCE_MODULES_DIR}/juce_audio_processors_headless/format_types/VST3_SDK"
        "${CMAKE_CURRENT_BINARY_DIR}/YodoVocalSplitEditor_artefacts/JuceLibraryCode")
    target_compile_definitions(reaper_track_tests PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_link_libraries(reaper_track_tests PRIVATE YodoVocalSplitEditor)
    add_test(NAME reaper_track_bridge COMMAND reaper_track_tests)
    find_program(YODO_LUA NAMES lua5.4 lua5.3 lua)
    if(YODO_LUA)
        add_test(NAME vocal_split_action COMMAND "${YODO_LUA}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/SplitActionTests.lua"
            "${CMAKE_CURRENT_SOURCE_DIR}/scripts/Yodo Split Vocal Artifacts.lua")
    endif()
endif()
