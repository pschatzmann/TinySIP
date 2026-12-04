# Every example is an Arduino sketch (.ino). On the desktop each one is built
# with Arduino-Emulator: setup()/loop() run as on a board, with the emulator's
# WiFiUDP and 127.0.0.1 in place of WiFi. Each sketch is one executable, named
# after the sketch (build/examples/SipClient, ...). Its settings come from the
# environment on the desktop (see the top of each sketch), so one executable
# serves every role: bob and alice are the same SipClient with other variables.

# tinysip_sketch(<target> <sketch.ino>)
function(tinysip_sketch name ino)
  set_source_files_properties(${ino} PROPERTIES LANGUAGE CXX)
  add_executable(${name} ${ino})
  target_compile_options(${name} PRIVATE -x c++)
  target_link_libraries(${name} PRIVATE tinysip_arduino)
endfunction()

tinysip_sketch(SipServer SipServer/SipServer.ino)

# a mock SIP provider (trunk) for the forwarding tests; TINYSIP_INBOUND_NUMBER sends one call to the server
tinysip_sketch(MockProvider MockProvider/MockProvider.ino)

tinysip_sketch(SipClient SipClient/SipClient.ino)

# The telephone screen needs TinyMaterialDesign (and TinyGPU for the SDL display).
if(TARGET TinyMaterialDesign)
  find_package(SDL2 REQUIRED)
  tinysip_sketch(TelephoneGUI TelephoneGUI/TelephoneGUI.ino)
  target_link_libraries(TelephoneGUI PRIVATE TinyMaterialDesign SDL2::SDL2)
  # the sketch's AnalogAudioStream is the emulator's analog driver (tinysip_desktop_audio, with audio-tools)
  if(TARGET tinysip_desktop_audio)
    target_link_libraries(TelephoneGUI PRIVATE tinysip_desktop_audio)
  endif()
  target_compile_definitions(TelephoneGUI PRIVATE TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE)

  # the server with its status screen
  tinysip_sketch(SipServerGUI SipServerGUI/SipServerGUI.ino)
  target_link_libraries(SipServerGUI PRIVATE TinyMaterialDesign SDL2::SDL2)
  # the board of the desktop always has its audio (MiniAudio)
  if(TARGET tinysip_desktop_audio)
    target_link_libraries(SipServerGUI PRIVATE tinysip_desktop_audio)
  endif()
  target_compile_definitions(SipServerGUI PRIVATE TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE)
endif()
