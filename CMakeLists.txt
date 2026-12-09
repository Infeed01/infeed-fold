cmake_minimum_required(VERSION 3.22)
project(INFEED_FOLD VERSION 4.17.2)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows: runtime C++ statico, così il plugin non richiede il Visual C++ Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(DEFINED JUCE_SOURCE_DIR_LOCAL)
    add_subdirectory(${JUCE_SOURCE_DIR_LOCAL} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(FOLD_FORMATS VST3)
if(APPLE)
    list(APPEND FOLD_FORMATS AU)
endif()

# Windows: interfaccia con WebView2 (Edge) collegato staticamente, nessuna DLL da installare
set(FOLD_WEBVIEW2 FALSE)
if(WIN32)
    set(FOLD_WEBVIEW2 TRUE)
endif()

juce_add_plugin(InfeedFold
    COMPANY_NAME "INFEED"
    BUNDLE_ID com.infeed.fold
    PLUGIN_MANUFACTURER_CODE Infd
    PLUGIN_CODE IfFd
    FORMATS ${FOLD_FORMATS}
    PRODUCT_NAME "FORGE KICK"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Distortion
    NEEDS_WEBVIEW2 ${FOLD_WEBVIEW2})

target_sources(InfeedFold PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/WebEditor.cpp)

# interfaccia web (HTML, immagini, font) incorporata nel plugin: funziona offline
juce_add_binary_data(ForgeUI SOURCES
    ui/index.html ui/knob.webp ui/logo.webp
    ui/art1_panel.webp ui/art2_panel.webp ui/art3_panel.webp ui/art4_panel.webp ui/art5_panel.webp ui/art6_panel.webp ui/anim1.webp ui/anim2.webp ui/anim3.webp ui/anim4.webp ui/anim5.webp ui/anim6.webp
    ui/Oswald.ttf ui/ShareTechMono.ttf ui/BigShoulders.ttf)

target_compile_definitions(InfeedFold PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    $<$<BOOL:${WIN32}>:JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1>)

if(MSVC)
    target_compile_options(InfeedFold PRIVATE /bigobj /utf-8)
endif()

target_link_libraries(InfeedFold
    PRIVATE
        ForgeUI
        juce::juce_audio_processors
        juce::juce_gui_extra
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

option(FOLD_TESTS "Build offline render test" OFF)
if(FOLD_TESTS)
    juce_add_console_app(FoldRender PRODUCT_NAME "FoldRender")
    target_sources(FoldRender PRIVATE tests/render.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldRender PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK")
    target_link_libraries(FoldRender PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldFuzz PRODUCT_NAME "FoldFuzz")
    target_sources(FoldFuzz PRIVATE tests/fuzz.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldFuzz PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK")
    target_compile_options(FoldFuzz PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1)
    target_link_options(FoldFuzz PRIVATE -fsanitize=address,undefined)
    target_link_libraries(FoldFuzz PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldLayerLock PRODUCT_NAME "FoldLayerLock")
    target_sources(FoldLayerLock PRIVATE tests/layerlock.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldLayerLock PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK")
    target_link_libraries(FoldLayerLock PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldUiDump PRODUCT_NAME "FoldUiDump")
    target_sources(FoldUiDump PRIVATE tests/uidump.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldUiDump PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK" JucePlugin_VersionString="4.17.2")
    target_link_libraries(FoldUiDump PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldPresets PRODUCT_NAME "FoldPresets")
    target_sources(FoldPresets PRIVATE tests/makepresets.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldPresets PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK")
    target_link_libraries(FoldPresets PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldModTest PRODUCT_NAME "FoldModTest")
    target_sources(FoldModTest PRIVATE tests/modtest.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldModTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK")
    target_link_libraries(FoldModTest PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
if(FOLD_TESTS)
    juce_add_console_app(FoldVideo PRODUCT_NAME "FoldVideo")
    target_sources(FoldVideo PRIVATE tests/video.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(FoldVideo PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="FORGE KICK" JucePlugin_VersionString="4.17.2")
    target_link_libraries(FoldVideo PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_gui_basics)
endif()
