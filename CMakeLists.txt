cmake_minimum_required(VERSION 3.22)
project(PaffettiDigger VERSION 0.6.1)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE: cartella passata da fuori (-DJUCE_DIR=...) oppure ./JUCE
if(NOT DEFINED JUCE_DIR)
    set(JUCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/JUCE)
endif()
add_subdirectory(${JUCE_DIR} JUCE)

# librerie di time-stretch (solo header): cartella con dentro signalsmith-stretch/ e signalsmith-linear/
if(NOT DEFINED PD_DEPS)
    set(PD_DEPS ${CMAKE_CURRENT_SOURCE_DIR}/deps)
endif()

option(PD_BUILD_PLUGIN "Compila il plugin" ON)
option(PD_BUILD_TESTS  "Compila il banco di prova (solo Linux)" OFF)

juce_add_binary_data(PDBinary SOURCES
    Resources/Fonts/PressStart2P-Regular.ttf
    Resources/Fonts/VT323-Regular.ttf
    engine/motore.py)

set(PD_SOURCES
    Source/Record.cpp
    Source/PadRender.cpp
    Source/PadFx.cpp
    Source/Crate.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

set(PD_DEFS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

set(PD_LIBS
    PDBinary
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags)

if(APPLE)
    set(PD_FORMATS VST3 AU)
else()
    set(PD_FORMATS VST3)
endif()

if(PD_BUILD_PLUGIN)
    juce_add_plugin(PaffettiDigger
        COMPANY_NAME "Black Loops"
        COMPANY_WEBSITE "https://blackloops.bandcamp.com"
        BUNDLE_ID com.blackloops.paffettidigger
        PLUGIN_MANUFACTURER_CODE Blkl
        PLUGIN_CODE Pdig
        FORMATS ${PD_FORMATS}
        PRODUCT_NAME "Paffetti Digger"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        VST3_CATEGORIES Instrument Sampler)
    target_sources(PaffettiDigger PRIVATE ${PD_SOURCES})
    target_include_directories(PaffettiDigger PRIVATE ${PD_DEPS} ${PD_DEPS}/signalsmith-stretch)
    target_compile_definitions(PaffettiDigger PUBLIC ${PD_DEFS})
    target_link_libraries(PaffettiDigger PRIVATE ${PD_LIBS})
endif()

if(PD_BUILD_TESTS)
    juce_add_console_app(PDTest PRODUCT_NAME "PDTest")
    target_sources(PDTest PRIVATE ${PD_SOURCES} Tests/TestMain.cpp)
    target_include_directories(PDTest PRIVATE ${PD_DEPS} ${PD_DEPS}/signalsmith-stretch)
    target_compile_definitions(PDTest PRIVATE ${PD_DEFS} JUCE_ALSA=0 JUCE_JACK=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="Paffetti Digger" JucePlugin_IsSynth=1 JucePlugin_WantsMidiInput=1
        JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_VersionString="0.6.1")
    target_link_libraries(PDTest PRIVATE ${PD_LIBS})
endif()
