cmake_minimum_required(VERSION 3.16)
project(tinysip VERSION 0.1.0 LANGUAGES CXX C)

option(TINYSIP_BUILD_TESTS "Build the unit and loopback tests" ON)
option(TINYSIP_BUILD_EXAMPLES "Build the desktop examples" ON)
option(TINYSIP_ARDUINO_EMULATOR "Build the Arduino API parts against Arduino-Emulator" ON)
option(TINYSIP_USE_AUDIOTOOLS "Build the RTP audio support with arduino-audio-tools" ON)

# Optional root folder containing Arduino libraries (TinySIP, TinyMDNS, etc.)
set(TINYSIP_ARDUINO_LIBRARIES_DIR "$ENV{ARDUINO_LIBRARIES_DIR}" CACHE PATH
    "Root Arduino libraries folder containing TinySIP dependencies")

macro(tinysip_arduino_lib_default var folder)
  if(NOT ${var} AND TINYSIP_ARDUINO_LIBRARIES_DIR AND EXISTS ${TINYSIP_ARDUINO_LIBRARIES_DIR}/${folder})
    set(${var} ${TINYSIP_ARDUINO_LIBRARIES_DIR}/${folder})
  endif()
endmacro()

# Local clones of the dependencies. When not set, Arduino-Emulator is fetched
# from GitHub; the audio support is left out when arduino-audio-tools is not found.
set(TINYSIP_ARDUINO_EMULATOR_DIR "$ENV{ARDUINO_EMULATOR_DIR}" CACHE PATH
    "Local clone of pschatzmann/Arduino-Emulator")
set(TINYSIP_AUDIOTOOLS_DIR "$ENV{AUDIOTOOLS_DIR}" CACHE PATH
    "Local clone of pschatzmann/arduino-audio-tools")
set(TINYSIP_CODEC_G7XX_DIR "$ENV{CODEC_G7XX_DIR}" CACHE PATH
    "Local clone of pschatzmann/codec-g7xx (G.711 used by arduino-audio-tools)")
set(TINYSIP_CODEC_HELIX_DIR "$ENV{CODEC_HELIX_DIR}" CACHE PATH
    "Local clone of pschatzmann/codec-helix (MP3/AAC/WAV decoder for the recording of the auto reply)")
tinysip_arduino_lib_default(TINYSIP_AUDIOTOOLS_DIR arduino-audio-tools)
tinysip_arduino_lib_default(TINYSIP_CODEC_G7XX_DIR codec-g7xx)
tinysip_arduino_lib_default(TINYSIP_CODEC_HELIX_DIR codec-helix)
set(TINYSIP_CODEC_G722_DIR "$ENV{CODEC_G722_DIR}" CACHE PATH
    "Local clone of pschatzmann/codec-g722 (G.722 wideband audio, optional)")
tinysip_arduino_lib_default(TINYSIP_CODEC_G722_DIR codec-g722)
set(TINYSIP_ESP32_FFT_DIR "$ENV{ESP32_FFT_DIR}" CACHE PATH
    "Local clone of pschatzmann/esp32-fft (the FFT of the echo canceller in the sketches)")
tinysip_arduino_lib_default(TINYSIP_ESP32_FFT_DIR esp32-fft)

# A dependency that is empty (not in the environment, or empty in the cache of an earlier configure)
# is taken from the sibling folder of this library, as TinyJSON and TinyFonts are.
macro(tinysip_sibling var folder)
  if(NOT ${var} AND EXISTS ${CMAKE_SOURCE_DIR}/../${folder}/CMakeLists.txt)
    set(${var} ${CMAKE_SOURCE_DIR}/../${folder})
  endif()
endmacro()
tinysip_sibling(TINYSIP_AUDIOTOOLS_DIR arduino-audio-tools)
tinysip_sibling(TINYSIP_CODEC_G7XX_DIR codec-g7xx)
tinysip_sibling(TINYSIP_CODEC_HELIX_DIR codec-helix)
if(NOT TINYSIP_CODEC_G722_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../codec-g722/g722_codec.h)
  set(TINYSIP_CODEC_G722_DIR ${CMAKE_SOURCE_DIR}/../codec-g722)
endif()
if(NOT TINYSIP_ESP32_FFT_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../esp32-fft/src/fft.h)
  set(TINYSIP_ESP32_FFT_DIR ${CMAKE_SOURCE_DIR}/../esp32-fft)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------- header only
add_library(tinysip INTERFACE)
add_library(tinysip::tinysip ALIAS tinysip)
target_include_directories(tinysip INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(tinysip INTERFACE cxx_std_17)

# TinyJSON (header-only, required): the JSON documents of the server (accounts, settings, messages), the
# user directory and the phone's settings. Found from TINYJSON_DIR, else from the sibling folder ../TinyJSON.
set(TINYJSON_DIR "$ENV{TINYJSON_DIR}" CACHE PATH "Local clone of pschatzmann/TinyJSON")
tinysip_arduino_lib_default(TINYJSON_DIR TinyJSON)
if(NOT TINYJSON_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../TinyJSON/src/TinyJSON.h)
  set(TINYJSON_DIR ${CMAKE_SOURCE_DIR}/../TinyJSON)
endif()
if(NOT TINYJSON_DIR OR NOT EXISTS ${TINYJSON_DIR}/src/TinyJSON.h)
  message(FATAL_ERROR "TinySIP: TinyJSON not found: clone pschatzmann/TinyJSON next to TinySIP or set TINYJSON_DIR")
endif()
target_include_directories(tinysip INTERFACE ${TINYJSON_DIR}/src)

# TinyMDNS (header-only): the SIP server advertises itself and the phones and the telephone find
# each other with it, on the boards and on the desktop. Found from TINYMDNS_DIR, else ../TinyMDNS.
set(TINYMDNS_DIR "$ENV{TINYMDNS_DIR}" CACHE PATH "Local clone of pschatzmann/TinyMDNS")
tinysip_arduino_lib_default(TINYMDNS_DIR TinyMDNS)
if(NOT TINYMDNS_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../TinyMDNS/src/TinyMDNS.h)
  set(TINYMDNS_DIR ${CMAKE_SOURCE_DIR}/../TinyMDNS)
endif()
if(NOT TINYMDNS_DIR OR NOT EXISTS ${TINYMDNS_DIR}/src/TinyMDNS.h)
  message(FATAL_ERROR "TinySIP needs TinyMDNS: set TINYMDNS_DIR to a local clone of pschatzmann/TinyMDNS")
endif()
target_include_directories(tinysip INTERFACE ${TINYMDNS_DIR}/src)

# ------------------------------------------------------- Arduino-Emulator (desktop)
# Provides the Arduino API (UDP, IPAddress, String, millis, Serial) on Linux.
if(TINYSIP_ARDUINO_EMULATOR)
  set(USE_HTTPS OFF CACHE BOOL "Arduino-Emulator: WiFiClientSecure with TLS")
  if(TINYSIP_ARDUINO_EMULATOR_DIR AND EXISTS ${TINYSIP_ARDUINO_EMULATOR_DIR}/CMakeLists.txt)
    add_subdirectory(${TINYSIP_ARDUINO_EMULATOR_DIR} ${CMAKE_BINARY_DIR}/arduino-emulator EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    FetchContent_Declare(arduino_emulator
      GIT_REPOSITORY https://github.com/pschatzmann/Arduino-Emulator.git
      GIT_TAG main
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(arduino_emulator)
  endif()

  add_library(tinysip_arduino INTERFACE)
  add_library(tinysip::arduino ALIAS tinysip_arduino)
  target_link_libraries(tinysip_arduino INTERFACE tinysip arduino_emulator)
  target_compile_definitions(tinysip_arduino INTERFACE TINYSIP_ARDUINO_EMULATOR=1)
  get_target_property(_emu_inc arduino_emulator INTERFACE_INCLUDE_DIRECTORIES)
  if(_emu_inc)
    target_include_directories(tinysip_arduino SYSTEM INTERFACE ${_emu_inc})
  endif()
endif()

# ---------------------------------------------- arduino-audio-tools (RTP audio)
# SipRtp.h uses AudioTools for the G.711 codec and the Stream / Print endpoints.
if(TINYSIP_USE_AUDIOTOOLS AND TINYSIP_ARDUINO_EMULATOR AND EXISTS ${TINYSIP_AUDIOTOOLS_DIR}/CMakeLists.txt
   AND EXISTS ${TINYSIP_CODEC_G7XX_DIR}/CMakeLists.txt)
  # codec-g7xx: the G.711 functions (g72x.h) that AudioTools calls
  set(BUILD_SHARED_LIBS OFF)
  add_subdirectory(${TINYSIP_CODEC_G7XX_DIR} ${CMAKE_BINARY_DIR}/codec-g7xx EXCLUDE_FROM_ALL)
  # audio-tools brings its own emulator unless told not to: we already have one
  set(ADD_ARDUINO_EMULATOR OFF CACHE BOOL "" FORCE)
  add_subdirectory(${TINYSIP_AUDIOTOOLS_DIR} ${CMAKE_BINARY_DIR}/arduino-audio-tools EXCLUDE_FROM_ALL)
  target_link_libraries(tinysip_arduino INTERFACE arduino-audio-tools arduino_libgxx)
  # desktop: std::thread for the audio-tools tasks and mutexes (the boards use FreeRTOS). Empty definitions, as
  # PlatformConfig/desktop.h defines them: set for every file, whatever its include order, and no redefinition.
  target_compile_definitions(tinysip_arduino INTERFACE USE_CPP_TASK= USE_STD_CONCURRENCY=)
  message(STATUS "TinySIP: RTP audio with arduino-audio-tools enabled")
  # desktop sound: MiniAudio through audio-tools' MiniAudioStream.
  # miniaudio.h is the one shipped with arduino-audio-tools (its MiniAudio example downloads it there).
  set(TINYSIP_MINIAUDIO_DIR "${TINYSIP_AUDIOTOOLS_DIR}/tests-cmake/etc/miniaudio" CACHE PATH
      "Directory containing miniaudio.h (arduino-audio-tools)")
  if(EXISTS ${TINYSIP_MINIAUDIO_DIR}/miniaudio.h)
    add_library(tinysip_desktop_audio INTERFACE)
    target_include_directories(tinysip_desktop_audio INTERFACE ${TINYSIP_MINIAUDIO_DIR})
    # the audio-tools headers use the Arduino API of the emulator on the desktop
    # AnalogAudioStream (the same audio class as on the ESP32) uses the Arduino analog driver of the emulator
    target_compile_definitions(tinysip_desktop_audio INTERFACE TINYSIP_DESKTOP_AUDIO=1 ARDUINO IS_DESKTOP=true
                               USE_ANALOG USE_ANALOG_ARDUINO)
    # MiniAudio needs the math library and, on Linux, pthread and dl
    if(UNIX AND NOT APPLE)
      target_link_libraries(tinysip_desktop_audio INTERFACE pthread dl)
    endif()
    target_link_libraries(tinysip_desktop_audio INTERFACE tinysip_arduino m)
    message(STATUS "TinySIP: desktop sound (MiniAudio) available")
  endif()
  # codec-g722: G.722 wideband audio for the calls (TINYSIP_USE_G722). Only its two sources: its own
  # CMakeLists.txt builds every .c of the folder, its test program too.
  if(EXISTS ${TINYSIP_CODEC_G722_DIR}/g722_codec.h)
    add_library(tinysip_g722 STATIC ${TINYSIP_CODEC_G722_DIR}/g722_encode.c ${TINYSIP_CODEC_G722_DIR}/g722_decode.c)
    target_include_directories(tinysip_g722 PUBLIC ${TINYSIP_CODEC_G722_DIR})
    target_link_libraries(tinysip_arduino INTERFACE tinysip_g722)
    target_compile_definitions(tinysip_arduino INTERFACE TINYSIP_USE_G722=1)
    message(STATUS "TinySIP: G.722 (codec-g722) enabled")
  else()
    message(STATUS "TinySIP: codec-g722 not found (set CODEC_G722_DIR): G.711 only")
  endif()
  # esp32-fft: the FFT of the echo canceller in the sketches (AudioESP32FFT, as on an ESP32)
  if(NOT EXISTS ${TINYSIP_ESP32_FFT_DIR}/src/fft.h)
    message(FATAL_ERROR "TinySIP: esp32-fft not found: clone pschatzmann/esp32-fft next to TinySIP or set ESP32_FFT_DIR")
  endif()
  add_library(tinysip_esp32_fft STATIC ${TINYSIP_ESP32_FFT_DIR}/src/fft.c)
  target_include_directories(tinysip_esp32_fft PUBLIC ${TINYSIP_ESP32_FFT_DIR}/src)
  target_link_libraries(tinysip_arduino INTERFACE tinysip_esp32_fft)
  # codec-helix: the Helix MP3/AAC/WAV decoder (SipRecording.h decodes the auto reply recording)
  if(EXISTS ${TINYSIP_CODEC_HELIX_DIR}/CMakeLists.txt)
    set(HELIX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(${TINYSIP_CODEC_HELIX_DIR} ${CMAKE_BINARY_DIR}/codec-helix EXCLUDE_FROM_ALL)
    target_link_libraries(tinysip_arduino INTERFACE arduino_helix)
    message(STATUS "TinySIP: Helix decoder (codec-helix) enabled")
  else()
    message(STATUS "TinySIP: codec-helix not found (set CODEC_HELIX_DIR): recordings cannot be decoded")
  endif()
else()
  # SipConfig.h turns the audio on by default: off when arduino-audio-tools is not there
  target_compile_definitions(tinysip_arduino INTERFACE TINYSIP_USE_AUDIOTOOLS=0)
  message(STATUS "TinySIP: RTP audio (arduino-audio-tools) not available, signalling only")
endif()

# ------------------------------------------- TinyMaterialDesign (telephone GUI)
# Optional: the GUI widget tinysip/guiclient/TelephoneGUI.h and its example need it.
set(TINYMD_DIR "$ENV{TINYMATERIALDESIGN_DIR}" CACHE PATH "Local clone of TinyMaterialDesign")
set(TINYGPU_DIR "$ENV{TINYGPU_DIR}" CACHE PATH "Local clone of TinyGPU (used by TinyMaterialDesign)")
tinysip_arduino_lib_default(TINYMD_DIR TinyMaterialDesign)
tinysip_arduino_lib_default(TINYGPU_DIR TinyGPU)
tinysip_sibling(TINYMD_DIR TinyMaterialDesign)
tinysip_sibling(TINYGPU_DIR TinyGPU)
if(TINYSIP_ARDUINO_EMULATOR AND EXISTS ${TINYMD_DIR}/CMakeLists.txt)
  if(TINYGPU_DIR AND EXISTS ${TINYGPU_DIR}/CMakeLists.txt)
    set(FETCHCONTENT_SOURCE_DIR_TINYGPU ${TINYGPU_DIR} CACHE PATH "" FORCE)
  endif()
  set(TMD_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(TMD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${TINYMD_DIR} ${CMAKE_BINARY_DIR}/TinyMaterialDesign EXCLUDE_FROM_ALL)
  message(STATUS "TinySIP: telephone GUI with TinyMaterialDesign enabled")
endif()

# TinyFonts (Lato fonts for the GUI examples): TINYFONTS_DIR, else ../TinyFonts.
set(TINYFONTS_DIR "$ENV{TINYFONTS_DIR}" CACHE PATH "Local clone of TinyFonts")
tinysip_arduino_lib_default(TINYFONTS_DIR TinyFonts)
if(NOT TINYFONTS_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../TinyFonts/src/TinyFontsGPU.h)
  set(TINYFONTS_DIR ${CMAKE_SOURCE_DIR}/../TinyFonts)
endif()
if(TINYFONTS_DIR AND EXISTS ${TINYFONTS_DIR}/src/TinyFontsGPU.h)
  target_include_directories(tinysip INTERFACE ${TINYFONTS_DIR}/src)
endif()

# ------------------------------------------------------------- tests / examples
if(TINYSIP_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# The examples are the Arduino sketches in examples/: they also build on the
# desktop (Arduino-Emulator), see examples/CMakeLists.txt
if(TINYSIP_BUILD_EXAMPLES AND TARGET tinysip_arduino)
  add_subdirectory(examples)
endif()
