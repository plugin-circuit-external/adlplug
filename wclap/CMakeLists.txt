# ADLplug and OPNplug as WCLAPs, see circuit-forge/cmake/circuit-forge.cmake for the two configurations. One configuration builds one
# of the two (CIRCUIT_FORGE_BUNDLE). Submodules: thirdparty/libADLMIDI, thirdparty/libOPNMIDI, thirdparty/simpleini.
cmake_minimum_required(VERSION 3.25)
project(adlplug-wclap LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CIRCUIT_FORGE "${CMAKE_CURRENT_LIST_DIR}/../../circuit-forge" CACHE PATH "circuit-forge checkout")
set(CIRCUIT_FORGE_BUNDLE "adlplug" CACHE STRING "adlplug or opnplug")

set(ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(THIRD_PARTY "${ROOT}/thirdparty")

# As in the original's CMakeLists.txt, without the cores whose licence is not clear or not free (NOTES.md)
if(CIRCUIT_FORGE_BUNDLE STREQUAL "adlplug")
    set(CHIP opl3)
    set(NAME "ADLplug")
    set(LIBRARY "${THIRD_PARTY}/libADLMIDI")
    set(FORMAT wopl)
    set(LIBRARY_SOURCES adlmidi.cpp adlmidi_load.cpp adlmidi_midiplay.cpp adlmidi_opl3.cpp adlmidi_private.cpp wopl/wopl_file.c
        chips/java_opl3.cpp chips/dosbox_opl3.cpp chips/opal_opl3.cpp chips/nuked_opl3_v174.cpp chips/nuked_opl3.cpp
        chips/dosbox/dbopl.cpp chips/nuked/nukedopl3.c chips/nuked/nukedopl3_174.c)
    set(DEFINITIONS ADLPLUG_OPL3 DISABLE_EMBEDDED_BANKS ADLMIDI_DISABLE_MIDI_SEQUENCER ADLMIDI_DISABLE_CPP_EXTRAS ADLMIDI_UNSTABLE_API=)
    set(CHIP_SOURCES adl/measurer/chips/dosbox/dbopl.cpp adl/measurer/chips/dosbox_opl3.cpp)
    set(WAVES opl3_waves)
    set(PICTURES adl adlmidi)
    set(BANK DMXOPL3.wopl)
elseif(CIRCUIT_FORGE_BUNDLE STREQUAL "opnplug")
    set(CHIP opn2)
    set(NAME "OPNplug")
    set(LIBRARY "${THIRD_PARTY}/libOPNMIDI")
    set(FORMAT wopn)
    set(LIBRARY_SOURCES opnmidi.cpp opnmidi_load.cpp opnmidi_midiplay.cpp opnmidi_opn2.cpp opnmidi_private.cpp wopn/wopn_file.c
        chips/nuked_opn2.cpp chips/gens_opn2.cpp chips/nuked/ym3438.c chips/gens/Ym2612_Emu.cpp)
    set(DEFINITIONS ADLPLUG_OPN2 OPNMIDI_DISABLE_MIDI_SEQUENCER OPNMIDI_DISABLE_MAME_EMULATOR OPNMIDI_DISABLE_GX_EMULATOR
        OPNMIDI_DISABLE_NP2_EMULATOR OPNMIDI_DISABLE_MAME_2608_EMULATOR OPNMIDI_UNSTABLE_API=)
    set(CHIP_SOURCES "")
    set(WAVES ssgeg_waves)
    set(PICTURES opn opnmidi)
    set(BANK DMXOPN2.wopn)
else()
    message(FATAL_ERROR "wclap/CMakeLists.txt has no ${CIRCUIT_FORGE_BUNDLE}")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS port.toml)
file(READ port.toml TEXTS)
if(NOT TEXTS MATCHES "\\[bundle\\.${CIRCUIT_FORGE_BUNDLE}\\]\ntitle = \"[^\"]+\"\ndescription = \"([^\"]+)\"")
    message(FATAL_ERROR "wclap/port.toml has no title and description of ${CIRCUIT_FORGE_BUNDLE}")
endif()
set(DESCRIPTION "${CMAKE_MATCH_1}")

set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="${NAME}" JucePlugin_Desc="${DESCRIPTION}" JucePlugin_Manufacturer="Jean Pierre Cimalando"
    JucePlugin_VersionString="1.0.2" JucePlugin_IsSynth=1 JucePlugin_WantsMidiInput=1
    JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=1)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")

set(BUNDLE "${CMAKE_BINARY_DIR}/${CIRCUIT_FORGE_BUNDLE}.wclap")

# In place of resources/*/banks.pak, whose banks have no licence (NOTES.md)
set(BANKS "${CMAKE_CURRENT_BINARY_DIR}/${CIRCUIT_FORGE_BUNDLE}.pak")
set(BANKS_FOLDER "${CMAKE_CURRENT_LIST_DIR}/banks")
add_custom_command(OUTPUT "${BANKS}"
    COMMAND python3 -B "${BANKS_FOLDER}/make_banks.py" ${CIRCUIT_FORGE_BUNDLE} "${BANKS}"
    DEPENDS "${BANKS_FOLDER}/make_banks.py" "${BANKS_FOLDER}/measured.json" "${BANKS_FOLDER}/${BANK}" VERBATIM)
set(FILES "${BANKS}")

set(SOURCES utility/midi.cc utility/simple_fifo.cc utility/pak.cc midi/insnames.cc messages.cc)
list(APPEND CHIP_SOURCES parameter_block.cc adl/chip_settings.cc adl/instrument.cc adl/instrument_properties.cc adl/player.cc adl/measurer/measurer.cpp)
if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    list(APPEND SOURCES bank_manager.cc worker.cc plugin_editor.cc configuration.cc ui/look_and_feel.cc
        ui/components/algorithm_component.cc ui/components/indicator_NxM.cc ui/components/knob_component.cc
        ui/components/midi_keyboard_ex.cc ui/components/new_program_editor.cc ui/components/program_name_editor.cc
        ui/components/styled_knobs.cc ui/components/vu_meter.cc ui/components/wave_label.cc ui/utility/emulator_icon.cc
        ui/utility/graphics.cc ui/utility/image.cc ui/utility/key_maps.cc ui/utility/knobman_skin.cc)
    list(APPEND CHIP_SOURCES ui/operator_editor.cc ui/about_component.cc ui/main_component.cc ui/components/algorithm_help.cc
        ui/components/${WAVES}.cc)

    list(TRANSFORM PICTURES REPLACE "(.+)" "${ROOT}/resources/ui/\\1.png")
    file(GLOB ARTWORK "${ROOT}/resources/ui/noto-emoji/*.png" "${ROOT}/resources/ui/fonts/*.ttf.gz")
    list(APPEND FILES ${PICTURES} ${ARTWORK} "${ROOT}/resources/ui/knob-skin.png" "${ROOT}/resources/ui/slider-skin.png")
else()
    list(APPEND SOURCES bank_manager.cc worker.cc plugin_state.cc plugin_processor.cc)
endif()
circuit_forge_binary_data(BINARY_DATA BinaryData ${FILES})
list(TRANSFORM SOURCES PREPEND "${ROOT}/sources/")
list(TRANSFORM CHIP_SOURCES PREPEND "${ROOT}/sources/${CHIP}/")
list(TRANSFORM LIBRARY_SOURCES PREPEND "${LIBRARY}/src/")

add_library(plugin_common OBJECT ${SOURCES} ${CHIP_SOURCES} ${LIBRARY_SOURCES} ${BINARY_DATA} resources.cpp)
target_include_directories(plugin_common PUBLIC "${CMAKE_CURRENT_LIST_DIR}" "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_BINARY_DIR}/generated" "${ROOT}/sources/${CHIP}" "${ROOT}/sources" "${THIRD_PARTY}/${FORMAT}"
    "${LIBRARY}/include" "${LIBRARY}/src" "${THIRD_PARTY}/folly" "${THIRD_PARTY}/simpleini")
target_compile_definitions(plugin_common PUBLIC ${DEFINITIONS} BWMIDI_DISABLE_MUS_SUPPORT BWMIDI_DISABLE_XMI_SUPPORT
    $<$<NOT:$<STREQUAL:${CIRCUIT_FORGE_VARIANT},editor>>:ADLPLUG_HEADLESS>)
target_compile_options(plugin_common PUBLIC -w PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t>) # its u8 texts are of C++11
target_link_libraries(plugin_common PUBLIC circuit_forge_juce)

if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    set(PAGE "${CMAKE_CURRENT_BINARY_DIR}/page/index.html")
    configure_file("${CMAKE_CURRENT_LIST_DIR}/index.html.in" "${PAGE}" @ONLY)
    target_sources(plugin_common PRIVATE "${THIRD_PARTY}/simpleini/ConvertUTF.cpp")

    add_executable(plugin_editor editor.cpp editor_processor.cpp)
    target_link_libraries(plugin_editor PRIVATE plugin_common)
    circuit_forge_editor(plugin_editor BUNDLE "${BUNDLE}" PAGE "${PAGE}")
else()
    add_executable(plugin_module module.cpp "${CIRCUIT_FORGE}/modules/wclap_juce/plugin.cpp")
    target_link_libraries(plugin_module PRIVATE plugin_common)
    set_source_files_properties(module.cpp PROPERTIES COMPILE_DEFINITIONS "ADLPLUG_ID=\"jpcima.${NAME}\";ADLPLUG_DESCRIPTION=\"${DESCRIPTION}\"")
    circuit_forge_module(plugin_module BUNDLE "${BUNDLE}")
    add_custom_command(TARGET plugin_module POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "${ROOT}/LICENSE" "${BUNDLE}/LICENSE" VERBATIM)
endif()
