# Unit tests (JUCE UnitTest framework). Links the plugin's shared-code static
# library so DSP classes and the full AudioProcessor can be exercised headless.
add_executable(AdvancedMBTests
    TestMain.cpp
    CrossoverTests.cpp
    EngineTests.cpp
    ProcessorTests.cpp
    ConformanceTests.cpp
    OversamplingTests.cpp
    FeatureTests.cpp
    EditorTests.cpp
)

target_include_directories(AdvancedMBTests PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,INCLUDE_DIRECTORIES>)
target_compile_definitions(AdvancedMBTests PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,COMPILE_DEFINITIONS>)
target_compile_features(AdvancedMBTests PRIVATE cxx_std_20)
target_link_libraries(AdvancedMBTests PRIVATE AdvancedMB pfs_test)

add_test(NAME AdvancedMBTests COMMAND AdvancedMBTests)

# Documentation screenshot host: opens the real editor in a window and runs the
# processor on a synthetic loop. Not a test; used by tools/capture_screenshots.sh.
add_executable(AdvancedMBDocShotHost DocShotHost.cpp)
target_include_directories(AdvancedMBDocShotHost PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,INCLUDE_DIRECTORIES>)
target_compile_definitions(AdvancedMBDocShotHost PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,COMPILE_DEFINITIONS>)
target_compile_features(AdvancedMBDocShotHost PRIVATE cxx_std_20)
target_link_libraries(AdvancedMBDocShotHost PRIVATE AdvancedMB)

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
