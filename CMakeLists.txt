cmake_minimum_required(VERSION 3.24)

project(JamFoundry VERSION 0.4.2 LANGUAGES C CXX)

# Keep the standalone application portable: embed the MSVC runtime instead of
# requiring the Visual C++ Redistributable on the target machine. Third-party
# VST3 binaries remain external and may still have their own dependencies.
if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "Use static MSVC runtime" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "JamFoundry targets Windows 10/11 and Linux.")
endif()

add_subdirectory(third_party/JUCE)

# The app's publishable key for the TONE3000 API (tone3000.com, account settings). It only
# identifies the app and may be public. Empty: the picture search for own models is not offered.
set(JAMFOUNDRY_TONE3000_CLIENT_ID "" CACHE STRING "TONE3000 publishable key (client_id) of this app")

# NeuralAmpModelerCore currently exposes source files and tools, rather than a
# consumer library target. Keep this integration local and explicit so its API
# can be updated independently of the app's DSP architecture.
file(GLOB NAM_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/NeuralAmpModelerCore/NAM/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/NeuralAmpModelerCore/NAM/*/*.cpp")

# Rubber Band Library (time-stretching / pitch-shifting, GPL-2.0-or-later) is
# compiled from its single-file build with the built-in FFT and resampler, so no
# separate library or extra runtime dependency is required.
set(RUBBERBAND_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rubberband/single/RubberBandSingle.cpp")
if (MSVC)
    set_source_files_properties(${RUBBERBAND_SOURCES} PROPERTIES COMPILE_OPTIONS "/W1")
endif()

# setBfree (GPL-2.0-or-later): the sound core of its tonewheel organ - tone
# generator, scanner vibrato, overdrive and rotary speaker - compiled unmodified
# as the engine of daw::Organ. SetBfreeHost.c stands in for the rest of the
# original program (controller table, configuration file, global sample rate).
set(SETBFREE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/setBfree")
set(SETBFREE_INCLUDES "${SETBFREE_DIR}/src" "${SETBFREE_DIR}/b_whirl" "${SETBFREE_DIR}/b_overdrive" "${SETBFREE_DIR}/b_reverb")
add_library(setbfree_core STATIC
    ${SETBFREE_DIR}/src/tonegen.c
    ${SETBFREE_DIR}/src/vibrato.c
    ${SETBFREE_DIR}/b_whirl/whirl.c
    ${SETBFREE_DIR}/b_whirl/eqcomp.c
    ${SETBFREE_DIR}/b_overdrive/overdrive.c
    src/daw/organ/SetBfreeHost.c
    src/daw/organ/SetBfreeHost.h
)
target_include_directories(setbfree_core PRIVATE ${SETBFREE_INCLUDES} src/daw/organ)
set_target_properties(setbfree_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (MSVC)
    # MSVC has no <strings.h>; the stand-in lives in src/daw/organ/msvc.
    target_include_directories(setbfree_core PRIVATE src/daw/organ/msvc)
    target_compile_definitions(setbfree_core PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
    target_compile_options(setbfree_core PRIVATE /W1)
else()
    target_compile_options(setbfree_core PRIVATE -w)
    target_link_libraries(setbfree_core PRIVATE m)
endif()
# Only the organ sees the headers of the core (they have common names such as main.h and midi.h).
set_source_files_properties(src/daw/Organ.cpp PROPERTIES INCLUDE_DIRECTORIES "${SETBFREE_INCLUDES}")

set(DAW_SOURCES
    src/daw/Arrangement.cpp
    src/daw/Arrangement.h
    src/daw/ArrangementEngine.cpp
    src/daw/ArrangementEngine.h
    src/daw/AudioCodecs.cpp
    src/daw/AudioCodecs.h
    src/daw/AudioData.cpp
    src/daw/AudioData.h
    src/audio/effects/LivePitchShifter.cpp
    src/audio/effects/LivePitchShifter.h
    src/audio/effects/CompressorProcessor.h
    src/audio/effects/FlipFlopOctaver.h
    src/daw/DawText.h
    src/daw/Drums.cpp
    src/daw/DrumStyles.cpp
    src/daw/DrumStyles.h
    src/daw/Harmony.cpp
    src/daw/Harmony.h
    src/daw/LoopTempo.cpp
    src/daw/LoopTempo.h
    src/daw/Accompaniment.cpp
    src/daw/Accompaniment.h
    src/daw/Synth.cpp
    src/daw/Synth.h
    src/daw/Drums.h
    src/presets/ChainLayout.cpp
    src/presets/ChainLayout.h
    src/daw/SampleKit.cpp
    src/daw/SampleKit.h
    src/daw/GuitarSampler.cpp
    src/daw/GuitarSampler.h
    src/daw/Organ.cpp
    src/daw/Organ.h
    src/daw/TimeStretcher.cpp
    src/daw/TimeStretcher.h
)

juce_add_gui_app(JamFoundry
    PRODUCT_NAME "JamFoundry"
    COMPANY_NAME "JamFoundry"
    BUNDLE_ID "com.jamfoundry.standalone"
    # The exe icon: 256 px comes from the big image (with the tagline), 16-48 px from the small
    # one without it. The small image must stay narrower than 256 px, or JUCE uses it for every size.
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icon/app-icon.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icon/app-icon-small.png"
    # HTTPS for the update check and the amp pictures on Linux. libcurl is loaded only when it is needed
    # (JUCE_LOAD_CURL_SYMBOLS_LAZILY), so the app still starts without it.
    NEEDS_CURL TRUE
)

target_sources(JamFoundry PRIVATE
    src/Main.cpp
    src/audio/AudioEngine.cpp
    src/audio/AudioEngine.h
    src/audio/setup/SetupLogic.cpp
    src/audio/setup/SetupLogic.h
    src/audio/setup/SetupProbe.h
    src/audio/setup/DeviceTuner.cpp
    src/audio/setup/DeviceTuner.h
    src/audio/setup/SimulatedDevices.cpp
    src/audio/setup/SimulatedDevices.h
    src/ui/onboarding/SetupWizard.cpp
    src/ui/onboarding/SetupWizard.h
    src/ui/onboarding/IntroAnimation.cpp
    src/ui/onboarding/IntroAnimation.h
    src/ui/components/BrandLogo.cpp
    src/ui/components/BrandLogo.h
    src/audio/NamProcessor.cpp
    src/audio/NamProcessor.h
    src/audio/IRProcessor.cpp
    src/audio/IRProcessor.h
    src/audio/RigChain.cpp
    src/audio/RigChain.h
    src/audio/ChainNodes.h
    src/audio/effects/GraphicEQProcessor.h
    src/audio/plugins/PluginInstrument.cpp
    src/audio/plugins/PluginInstrument.h
    src/audio/plugins/Vst3Slot.cpp
    src/ui/plugins/NamPedalPanel.cpp
    src/audio/plugins/PluginCatalog.cpp
    src/audio/plugins/WindowsPluginBridge.cpp
    src/ui/plugins/PluginManagerComponent.cpp
    src/audio/NamPedalProcessor.cpp
    src/audio/effects/DriveProcessor.cpp
    src/audio/effects/DriveProcessor.h
    src/library/LibraryManager.cpp
    src/library/LibraryManager.h
    src/library/ModelFolder.cpp
    src/library/ModelFolder.h
    src/library/NamLibrary.h
    src/library/IRLibrary.h
    src/library/CuratedAmpLibrary.cpp
    src/library/RigLibrary.cpp
    src/library/AmpImageStore.cpp
    src/library/AmpImageStore.h
    src/library/Tone3000.cpp
    src/library/Tone3000.h
    src/library/AmpImageFetcher.cpp
    src/library/AmpImageFetcher.h
    src/library/CuratedAmpLibrary.h
    src/presets/PresetManager.cpp
    src/presets/PresetManager.h
    src/playback/FilePlayer.cpp
    src/playback/FilePlayer.h
    src/playback/Recorder.cpp
    src/playback/Recorder.h
    src/diagnostics/PerformanceMonitor.cpp
    src/diagnostics/PerformanceMonitor.h
    src/diagnostics/Logger.cpp
    src/diagnostics/Logger.h
    src/diagnostics/CrashHandler.cpp
    src/diagnostics/CrashHandler.h
    src/diagnostics/DeviceLogging.cpp
    src/diagnostics/DeviceLogging.h
    src/diagnostics/FlightRecorder.cpp
    src/diagnostics/FlightRecorder.h
    src/diagnostics/SystemProbe.cpp
    src/diagnostics/SystemProbe.h
    src/diagnostics/ProblemReport.cpp
    src/diagnostics/ProblemReport.h
    src/config/AppSettings.cpp
    src/config/AppSettings.h
    src/ui/MainComponent.cpp
    src/ui/MainComponent.h
    src/ui/presets/PresetManagementComponent.cpp
    src/ui/presets/PresetManagementComponent.h
    src/ui/components/AmberTheme.cpp
    src/ui/components/Icons.cpp
    src/ui/components/AmberTheme.h
    src/ui/components/HeaderControls.cpp
    src/ui/components/HeaderControls.h
    src/ui/components/WindowChrome.cpp
    src/ui/components/RotaryParameterControl.cpp
    src/ui/components/RotaryParameterControl.h
    src/ui/components/AudioMeter.cpp
    src/ui/components/AudioMeter.h
    src/ui/diagnostics/DiagnosticsPanel.cpp
    src/ui/diagnostics/DiagnosticsPanel.h
    src/ui/diagnostics/ProblemReporter.cpp
    src/ui/diagnostics/ProblemReporter.h
    src/ui/library/LibraryBrowser.cpp
    src/ui/library/LibraryBrowser.h
    src/ui/effects/EffectParameterPanel.cpp
    src/ui/effects/EffectParameterPanel.h
    src/ui/playback/WavFileBrowser.cpp
    src/ui/playback/WavFileBrowser.h
    src/daw/ArrangementController.cpp
    src/daw/ArrangementController.h
    src/ui/rig/ChainBlocks.cpp
    src/ui/rig/ChainBlocks.h
    src/ui/rig/SignalChainStrip.cpp
    src/ui/rig/AmpImagePanel.cpp
    src/ui/rig/AmpImagePanel.h
    src/ui/rig/SignalChainStrip.h
    src/ui/shortcuts/Shortcuts.cpp
    src/ui/shortcuts/Shortcuts.h
    src/ui/arrangement/ArrangementView.cpp
    src/ui/arrangement/ArrangementView.h
    src/ui/arrangement/DrumMachineComponent.cpp
    src/ui/arrangement/PianoRollComponent.cpp
    src/ui/arrangement/PianoRollComponent.h
    src/ui/arrangement/DrumMachineComponent.h
    src/ui/arrangement/TrackFxComponent.cpp
    src/ui/arrangement/TrackFxComponent.h
    src/ui/effects/GraphicEqComponent.cpp
    src/ui/effects/GraphicEqComponent.h
    src/ui/effects/PitchShiftComponent.cpp
    src/ui/effects/PitchShiftComponent.h
    src/ui/arrangement/TimelineComponent.cpp
    src/ui/arrangement/TimelineComponent.h
    src/ui/arrangement/TrackHeaderComponent.cpp
    src/ui/arrangement/ExportRangeBar.cpp
    src/ui/arrangement/ExportRangeBar.h
    src/ui/arrangement/LoopBar.cpp
    src/ui/arrangement/LoopBar.h
    src/ui/arrangement/ChordTrackBar.cpp
    src/ui/arrangement/ChordTrackBar.h
    src/ui/arrangement/ChordProgressionEditor.cpp
    src/ui/arrangement/ChordProgressionEditor.h
    src/ui/arrangement/DrumArrangementEditor.cpp
    src/ui/arrangement/DrumArrangementEditor.h
    src/ui/arrangement/JamTrackPanel.cpp
    src/ui/arrangement/JamTrackPanel.h
    src/ui/arrangement/OrganEditor.cpp
    src/ui/arrangement/OrganEditor.h
    src/ui/arrangement/TrackHeaderComponent.h
    src/ui/settings/UpdatePage.cpp
    src/ui/settings/UpdatePage.h
    src/update/UpdateLogic.cpp
    src/update/UpdateLogic.h
    src/update/Updater.cpp
    src/update/Updater.h
    ${DAW_SOURCES}
    ${RUBBERBAND_SOURCES}
    ${NAM_CORE_SOURCES}
)

target_include_directories(JamFoundry PRIVATE
    src
    third_party/rubberband
    third_party/NeuralAmpModelerCore
    third_party/NeuralAmpModelerCore/Dependencies/eigen
    third_party/NeuralAmpModelerCore/Dependencies/nlohmann
)

target_compile_definitions(JamFoundry PRIVATE
    JAMFOUNDRY_VERSION="${PROJECT_VERSION}"
    JUCE_PLUGINHOST_VST3=1
    $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>
    # ASIO driver diagnostics go to the log file (see AudioEngine).
    $<$<PLATFORM_ID:Windows>:JUCE_ASIO_DEBUGGING=1>
    $<$<PLATFORM_ID:Windows>:JUCE_WASAPI=1>
    JUCE_DIRECTSOUND=0
    # Linux: ALSA, and JACK (also served by PipeWire) for low latencies.
    $<$<PLATFORM_ID:Linux>:JUCE_ALSA=1>
    $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>
    JUCE_WEB_BROWSER=0
    JUCE_LOAD_CURL_SYMBOLS_LAZILY=1
    JAMFOUNDRY_TONE3000_CLIENT_ID="${JAMFOUNDRY_TONE3000_CLIENT_ID}"
    JUCE_MODAL_LOOPS_PERMITTED=1
    NAM_ENABLE_A2_FAST
    NAM_SAMPLE_FLOAT
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

# SystemProbe reads Windows' performance counters and process list.
if (WIN32)
    target_link_libraries(JamFoundry PRIVATE pdh psapi)
endif()

target_link_libraries(JamFoundry PRIVATE
    setbfree_core
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_utils
    juce::juce_cryptography
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_gui_extra
)

if (MSVC)
    target_compile_options(JamFoundry PRIVATE /W4 /permissive- /utf-8)
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # libcurl is only opened at runtime (see NEEDS_CURL above); no hard dependency in the binary.
    target_link_options(JamFoundry PRIVATE "LINKER:--as-needed")
endif()

# "Ton Tuner": the tuner as a VST3 plugin, shipped next to the app (and usable in other hosts).
juce_add_plugin(TonTuner
    PRODUCT_NAME "Ton Tuner"
    COMPANY_NAME "JamFoundry"
    BUNDLE_ID de.jamfoundry.tontuner
    PLUGIN_MANUFACTURER_CODE Tona
    PLUGIN_CODE TTun
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx Analyzer
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(TonTuner PRIVATE src/tuner/TunerPlugin.cpp src/tuner/PitchDetector.cpp
    src/ui/components/AmberTheme.cpp) # the shared G2 corner shape
target_include_directories(TonTuner PRIVATE src)
target_compile_definitions(TonTuner PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(TonTuner PRIVATE juce::juce_audio_utils juce::juce_audio_processors
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

option(JAMFOUNDRY_BUILD_TESTS "Build the unit tests" ON)
if (JAMFOUNDRY_BUILD_TESTS)
    enable_testing()
    juce_add_console_app(JamFoundryTests)
    target_sources(JamFoundryTests PRIVATE
        tests/TestMain.cpp
        tests/CoreTests.cpp
        tests/DriveVoicingTests.cpp
        src/library/LibraryManager.cpp
        src/library/ModelFolder.cpp
        src/library/CuratedAmpLibrary.cpp
        src/library/AmpImageStore.cpp
        src/library/Tone3000.cpp
        src/library/AmpImageFetcher.cpp
        tests/AmpImageTests.cpp
        src/presets/PresetManager.cpp
        src/playback/FilePlayer.cpp
        src/playback/Recorder.cpp
        src/diagnostics/PerformanceMonitor.cpp
        src/diagnostics/FlightRecorder.cpp
        src/diagnostics/SystemProbe.cpp
        src/diagnostics/ProblemReport.cpp
        tests/DiagnosticsTests.cpp
        src/audio/effects/DriveProcessor.cpp
        tests/ArrangementTests.cpp
        tests/LoopTests.cpp
        src/daw/ArrangementController.cpp
        tests/BundledModelTests.cpp
        tests/MixingTests.cpp
        tests/DrumKitTests.cpp
        tests/RockAccompanimentTests.cpp
        tests/OrganTests.cpp
        tests/ChainLayoutTests.cpp
        tests/TunerTests.cpp
        tests/SetupTests.cpp
        tests/UpdateTests.cpp
        src/update/UpdateLogic.cpp
        src/audio/setup/SetupLogic.cpp
        src/audio/plugins/PluginCatalog.cpp
        src/audio/plugins/WindowsPluginBridge.cpp
        src/tuner/PitchDetector.cpp
            src/ui/shortcuts/Shortcuts.cpp
        ${DAW_SOURCES}
        ${RUBBERBAND_SOURCES}
        ${NAM_CORE_SOURCES}
    )
    target_include_directories(JamFoundryTests PRIVATE src third_party/rubberband third_party/NeuralAmpModelerCore
        third_party/NeuralAmpModelerCore/Dependencies/eigen third_party/NeuralAmpModelerCore/Dependencies/nlohmann)
    # JUCE_MODAL_LOOPS_PERMITTED: tests that wait for work handed to the message thread run its loop themselves.
    target_compile_definitions(JamFoundryTests PRIVATE JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST NOMINMAX WIN32_LEAN_AND_MEAN
        JAMFOUNDRY_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources")
    if (WIN32)
        target_link_libraries(JamFoundryTests PRIVATE pdh psapi)
    endif()
    target_link_libraries(JamFoundryTests PRIVATE
        setbfree_core
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_data_structures
        juce::juce_dsp
        juce::juce_events
        juce::juce_graphics
        juce::juce_gui_extra
    )
    if (MSVC)
        target_compile_options(JamFoundryTests PRIVATE /utf-8 /bigobj)
    endif()
    add_test(NAME JamFoundryTests COMMAND JamFoundryTests)
endif()

include(GNUInstallDirs)
juce_add_console_app(DriveAudition)
set_target_properties(DriveAudition PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(DriveAudition PRIVATE tests/DriveAudition.cpp src/audio/effects/DriveProcessor.cpp ${NAM_CORE_SOURCES})
target_include_directories(DriveAudition PRIVATE src third_party/NeuralAmpModelerCore
    third_party/NeuralAmpModelerCore/Dependencies/eigen third_party/NeuralAmpModelerCore/Dependencies/nlohmann)
target_compile_definitions(DriveAudition PRIVATE NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST JUCE_USE_CURL=0 NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(DriveAudition PRIVATE juce::juce_audio_formats juce::juce_dsp)
if (MSVC)
    target_compile_options(DriveAudition PRIVATE /utf-8)
endif()
# Offline audition of the rock accompaniment (stems and mix as WAV files).
juce_add_console_app(RockAudition)
set_target_properties(RockAudition PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(RockAudition PRIVATE tests/RockAudition.cpp ${DAW_SOURCES} ${RUBBERBAND_SOURCES} ${NAM_CORE_SOURCES})
target_include_directories(RockAudition PRIVATE src third_party/rubberband third_party/NeuralAmpModelerCore
    third_party/NeuralAmpModelerCore/Dependencies/eigen third_party/NeuralAmpModelerCore/Dependencies/nlohmann)
target_compile_definitions(RockAudition PRIVATE NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST JUCE_USE_CURL=0 NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RockAudition PRIVATE setbfree_core juce::juce_audio_devices juce::juce_audio_processors juce::juce_audio_formats
    juce::juce_data_structures juce::juce_dsp juce::juce_events juce::juce_graphics juce::juce_gui_extra)
if (MSVC)
    target_compile_options(RockAudition PRIVATE /utf-8 /bigobj)
endif()
install(TARGETS JamFoundry
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY resources/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/JamFoundry/resources
)
