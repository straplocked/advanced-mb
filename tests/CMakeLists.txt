# Unit tests (JUCE UnitTest framework). Links the plugin's shared-code static
# library so DSP classes and the full AudioProcessor can be exercised headless.
add_executable(AdvancedMBTests
    TestMain.cpp
    CrossoverTests.cpp
    EngineTests.cpp
    ProcessorTests.cpp
)

target_include_directories(AdvancedMBTests PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,INCLUDE_DIRECTORIES>)
target_compile_definitions(AdvancedMBTests PRIVATE
    $<TARGET_PROPERTY:AdvancedMB,COMPILE_DEFINITIONS>)
target_compile_features(AdvancedMBTests PRIVATE cxx_std_20)
target_link_libraries(AdvancedMBTests PRIVATE AdvancedMB)

add_test(NAME AdvancedMBTests COMMAND AdvancedMBTests)
