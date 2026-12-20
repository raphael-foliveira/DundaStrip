cmake_minimum_required(VERSION 3.25)
# Embed MSVC debug information to avoid the compiler PDB service during
# CMake's compiler checks and object compilation. Respect explicit overrides.
if(NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
endif()
project(DundaStrip VERSION 0.10.2 LANGUAGES C CXX)



set(VST3_SDK_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../vst3sdk" CACHE PATH "Steinberg VST3 SDK")
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
set(SMTG_RUN_VST_VALIDATOR ON CACHE BOOL "")
set(SMTG_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_subdirectory("${VST3_SDK_PATH}" sdk)
list(APPEND CMAKE_MODULE_PATH "${VST3_SDK_PATH}/cmake/modules")
set(public_sdk_SOURCE_DIR "${VST3_SDK_PATH}/public.sdk")
include(SMTG_AddVST3Library)

smtg_add_vst3plugin(DundaStrip Plugin.cpp Editor.cpp Dsp.h DriveModels.h PinkCalibration.h BellCalibration.h Plugin.h Params.h Analyzer.h LevelMeter.h ReductionMeter.h)
get_property(dundastrip_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(SMTG_CREATE_BUNDLE_FOR_WINDOWS AND NOT dundastrip_multi_config)
    # The SDK sets the bundle's binary directory only for multi-config generators.
    get_target_property(dundastrip_bundle DundaStrip SMTG_PLUGIN_PACKAGE_PATH)
    get_target_property(dundastrip_contents DundaStrip SMTG_PLUGIN_PACKAGE_CONTENTS)
    get_target_property(dundastrip_arch DundaStrip SMTG_WIN_ARCHITECTURE_NAME)
    set_property(TARGET DundaStrip PROPERTY LIBRARY_OUTPUT_DIRECTORY
        "${dundastrip_bundle}/${dundastrip_contents}/${dundastrip_arch}")
endif()
if(MSVC AND CMAKE_MSVC_DEBUG_INFORMATION_FORMAT STREQUAL "Embedded")
    # The SDK adds /Zi after CMake's /Z7 for plug-in Release targets.
    get_target_property(dundastrip_compile_options DundaStrip COMPILE_OPTIONS)
    list(REMOVE_ITEM dundastrip_compile_options "$<$<CONFIG:RELEASE>:/Zi>")
    set_property(TARGET DundaStrip PROPERTY COMPILE_OPTIONS "${dundastrip_compile_options}")
endif()
target_link_libraries(DundaStrip PRIVATE sdk)
target_compile_features(DundaStrip PRIVATE cxx_std_17)

target_link_libraries(DundaStrip PRIVATE gdiplus)
target_compile_definitions(DundaStrip PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(DundaStrip PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

if(MSVC)
    target_link_options(DundaStrip PRIVATE /PDBALTPATH:%_PDB%)
endif()
smtg_target_configure_version_file(DundaStrip)
smtg_target_add_plugin_resources(DundaStrip RESOURCES "${VST3_SDK_PATH}/LICENSE.txt")


include(CTest)
if(BUILD_TESTING)
    add_executable(DspTests DspTests.cpp)
    target_compile_features(DspTests PRIVATE cxx_std_17)
    add_test(NAME SignalPath COMMAND DspTests)
    add_executable(EditorTests EditorTests.cpp "${public_sdk_SOURCE_DIR}/source/common/memorystream.cpp")
    target_compile_features(EditorTests PRIVATE cxx_std_17)
    target_compile_definitions(EditorTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    target_link_libraries(EditorTests PRIVATE sdk sdk_hosting gdiplus)
    add_dependencies(EditorTests DundaStrip)
    add_test(NAME Editor COMMAND EditorTests "$<TARGET_FILE:DundaStrip>")
endif()
