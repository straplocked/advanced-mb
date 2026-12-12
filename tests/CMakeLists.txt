# DSP regression tests (no plugin wrapper, no GUI).
juce_add_console_app(AdvancedMBDspTests PRODUCT_NAME "AdvancedMBDspTests")

target_sources(AdvancedMBDspTests PRIVATE
    DspTests.cpp
    ${CMAKE_SOURCE_DIR}/source/dsp/BandCompressorCore.cpp
    ${CMAKE_SOURCE_DIR}/source/dsp/EnvelopeFollower.cpp
    ${CMAKE_SOURCE_DIR}/source/dsp/LevelDetector.cpp)

target_include_directories(AdvancedMBDspTests PRIVATE ${CMAKE_SOURCE_DIR}/source)

target_compile_definitions(AdvancedMBDspTests PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)

target_link_libraries(AdvancedMBDspTests PRIVATE
    juce::juce_audio_basics juce::juce_data_structures
    juce::juce_recommended_config_flags)

add_test(NAME AdvancedMBDspTests COMMAND AdvancedMBDspTests)
