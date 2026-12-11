cmake_minimum_required(VERSION 3.24)

# Must be set before the first project() call to take effect.
# CI overrides CMAKE_OSX_ARCHITECTURES explicitly for release/universal builds;
# local builds are left at the native architecture.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target" FORCE)

# JUCE's build tooling (juceaide) and some CMake find-modules it triggers
# (e.g. FindThreads) expect the C toolchain to be available; declaring it
# here at the top level avoids it being enabled implicitly deeper inside
# JUCE's CMake helpers, which has been observed to break Ninja's generate
# step (missing CMAKE_C_COMPILE_OBJECT rule variable).
project(Miserere VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(cmake/CPM.cmake)

# CPMAddPackage automatically respects the CPM_SOURCE_CACHE environment
# variable if it is set, reusing a shared package cache across builds/checkouts.
if(DEFINED ENV{CPM_SOURCE_CACHE})
    message(STATUS "Miserere: using CPM_SOURCE_CACHE at $ENV{CPM_SOURCE_CACHE}")
endif()

CPMAddPackage(
    NAME JUCE
    GITHUB_REPOSITORY juce-framework/JUCE
    GIT_TAG 8.0.18-security
    GIT_SHALLOW TRUE
)

# ==============================================================================
# Plugin target
# ==============================================================================

juce_add_plugin(Miserere
    # The trading name, not the legal person. This is the string a host groups
    # plugins by - Logic's plugin manager, Cubase's vendor column, Reaper's FX
    # browser - and the suite ships under one brand. Display only: the VST3
    # class ID derives from PLUGIN_MANUFACTURER_CODE + PLUGIN_CODE alone (JUCE
    # 8.0.14, juce_VST3ModuleInfo.h, VST3Interface::jucePluginId) and the Audio
    # Unit identity triple stays (aufx, Miserere's PLUGIN_CODE, Yvsv), so no
    # existing session is disturbed. See docs/branding.md.
    COMPANY_NAME "Basilica Audio"
    # DELIBERATELY NOT RENAMED to com.basilicaaudio.*, and not an oversight.
    # The bundle ID is how a host recognises this plugin across sessions, and
    # how every preset file ever written names it ("plugin" field). Changing it
    # makes every existing project treat this as a different plugin, for no
    # user-visible benefit - nothing a customer sees flows from it. Recorded in
    # basilica-audio/.github docs/adr/0001-suite-vendor-identity.md.
    BUNDLE_ID com.yvesvogl.miserere
    PLUGIN_MANUFACTURER_CODE Yvsv
    PLUGIN_CODE Msrr
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "Miserere"
    COMPANY_WEBSITE "https://basilica-audio.github.io/website/"
    # Names the legal person, not the trading name above, and stays that way:
    # Basilica Audio is how the suite is sold, Yves Vogl is who holds the
    # copyright. Aligning the two would make this notice less accurate.
    COMPANY_COPYRIGHT "Copyright (c) 2026 Yves Vogl"
    DESCRIPTION "Parallel vocal chain: a direct path plus four blendable return busses"
    VST3_CATEGORIES Fx Dynamics
    COPY_PLUGIN_AFTER_BUILD TRUE
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    ICON_BIG "docs/assets/icon.png"
)

# ==============================================================================
# Embedded assets: M2 preset system factory presets (presets/factory/*.json)
# and the M2 i18n frame's German translation (resources/i18n/de.txt). See
# src/presets/PresetManager.h and src/presets/Localisation.h - both consume
# these purely via BinaryData:: symbols passed in from PluginProcessor.cpp/
# PluginEditor.cpp, never by including BinaryData.h themselves, so they stay
# portable to sibling plugins (see docs/preset-system-notes.md in nave, the
# M2 pilot implementation).
# ==============================================================================

juce_add_binary_data(MiserereBinaryData SOURCES
    presets/factory/default.json
    presets/factory/classicParallelBlend.json
    presets/factory/crushForward.json
    presets/factory/silkSandwich.json
    presets/factory/wideAndWet.json
    presets/factory/directChannelOnly.json
    presets/factory/gentleBus.json
    presets/factory/roughMixGlue.json
    presets/factory/whisperThicken.json
    presets/factory/aggressiveRockVocal.json
    presets/factory/tapeSlap75.json
    presets/factory/wornSlap.json
    presets/factory/bvMode.json
    resources/i18n/de.txt
    # Suite typography: EB Garamond, OFL licensed
    # (resources/fonts/OFL-EBGaramond.txt) - consumed by
    # src/gui/PlateTypography.h as the single source of every glyph the
    # wave-3 composited editor letters live over the plate.
    resources/fonts/EBGaramond-Regular.ttf
    resources/fonts/EBGaramond-SemiBold.ttf
    # Wave-3 photoreal "composited plate" GUI (see src/PluginEditor.h): the
    # approved empty master plate, the suite control sprites
    # (feathered-alpha crops from approved master renders - provenance in
    # the gui-pipeline scaffold's sprite-library/provenance.md, incl. the
    # D3 fader track/cap pair), and the layout manifest that maps every
    # parameter id to a sprite type + plate position.
    resources/gui/plate_miserere.png
    resources/gui/sprite_knob.png
    resources/gui/sprite_toggle_up.png
    resources/gui/sprite_gr_dial.png
    resources/gui/sprite_fader_track.png
    resources/gui/sprite_fader_cap.png
    resources/gui/layout-manifest.json
)

# ==============================================================================
# SharedCode: an INTERFACE target carrying the plugin's sources, definitions,
# and library links so that both the plugin targets (AU/VST3/Standalone) and
# the Tests executable compile the exact same code (Pamplejuce pattern, see
# https://github.com/sudara/pamplejuce), avoiding ODR violations between them.
# ==============================================================================

add_library(SharedCode INTERFACE)

target_compile_features(SharedCode INTERFACE cxx_std_20)

file(GLOB_RECURSE MiserereSources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

target_sources(SharedCode INTERFACE ${MiserereSources})

target_include_directories(SharedCode INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(SharedCode INTERFACE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    # AGPLv3 usage permits disabling the splash screen.
    JUCE_DISPLAY_SPLASH_SCREEN=0
    # processBlock() holds a juce::ScopedNoDenormals, which forces FTZ/DAZ for
    # the whole audio callback, so juce_dsp's per-block snap-to-zero passes are
    # redundant work on the audio thread. juce_dsp.h (JUCE 8.0.14) documents
    # disabling the flag as safe exactly in this case. It also keeps denormal
    # tail tests honest: the library no longer masks a missing FTZ path.
    # Fleet decision: basilica-audio/Crypta#99. The engines carry their own
    # boundary flushes (see basilica-audio/Miserere#46), so the exact-zero
    # resting guarantee no longer depends on this library pass.
    JUCE_DSP_ENABLE_SNAP_TO_ZERO=0
)

# Add any extra juce:: modules a specific plugin needs (e.g. juce_audio_formats
# for reading impulse-response files) to this list.
target_link_libraries(SharedCode INTERFACE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
    MiserereBinaryData
)

target_link_libraries(Miserere PRIVATE SharedCode)

# ==============================================================================
# Tests
# ==============================================================================

enable_testing()
set(CTEST_OUTPUT_ON_FAILURE ON)

CPMAddPackage(
    NAME Catch2
    GITHUB_REPOSITORY catchorg/Catch2
    GIT_TAG v3.16.1
)

file(GLOB_RECURSE MiserereTestSources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h")

add_executable(Tests ${MiserereTestSources})

target_compile_features(Tests PRIVATE cxx_std_20)

target_link_libraries(Tests PRIVATE SharedCode Catch2::Catch2)

# Copy over the plugin target's compile definitions (JucePlugin_* macros etc.)
# so plugin code compiles identically when built as part of the Tests binary.
target_compile_definitions(Tests PRIVATE
    $<TARGET_PROPERTY:Miserere,COMPILE_DEFINITIONS>
    JUCE_MODAL_LOOPS_PERMITTED=1
    # Checked-in test assets (e.g. the v0.4.0 state-migration fixture,
    # tests/fixtures/state_v0_4_0.xml - see StateTests.cpp).
    MSRR_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
    # tests/gui/EditorSnapshotTests.cpp regenerates docs/gui-preview.png
    # from the real editor draw chain (suite proof-chain rule) - it needs
    # the repository root to land the file next to the docs it documents.
    MSRR_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

set_target_properties(Tests PROPERTIES XCODE_GENERATE_SCHEME ON)

include(${Catch2_SOURCE_DIR}/extras/Catch.cmake)

if(CMAKE_GENERATOR STREQUAL "Xcode")
    set(MiserereDiscoveryMode PRE_TEST)
else()
    set(MiserereDiscoveryMode POST_BUILD)
endif()

catch_discover_tests(Tests DISCOVERY_MODE ${MiserereDiscoveryMode})
