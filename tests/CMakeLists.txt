# Unit tests (no Arduino dependency), loopback integration tests and the
# RTP media test (needs arduino-audio-tools). All of them run on the desktop
# with Arduino-Emulator. The desktop board is the one the GUI code selects (the include of boards/).
add_compile_definitions(IS_DESKTOP=true)

add_executable(tinysip_tests
  test_main.cpp
  test_units.cpp
  test_loopback.cpp
  test_callback.cpp
  test_media.cpp
  test_fuzz.cpp)
target_link_libraries(tinysip_tests PRIVATE tinysip_arduino)
target_compile_options(tinysip_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_test(NAME tinysip COMMAND tinysip_tests)

# Timer C of the server with a short timeout (1.5 s instead of 185 s): a separate binary, the other
# tests keep the default
add_executable(tinysip_timer_c_test test_main.cpp test_timer_c.cpp)
target_link_libraries(tinysip_timer_c_test PRIVATE tinysip_arduino)
target_compile_definitions(tinysip_timer_c_test PRIVATE TINYSIP_INVITE_TIMEOUT_MS=1500UL)
add_test(NAME tinysip_timer_c COMMAND tinysip_timer_c_test)

# The storages of the files (SipStorage): SD_MMC, SD, SMB (TinySMB) and FTP (TinyFTP). The SMB and FTP
# servers run in a thread, reached through the in-memory network of the TinyFTP tests. Needs the
# sibling folders ../TinySMB and ../TinyFTP (or TINYSMB_DIR and TINYFTP_DIR).
set(TINYSMB_DIR "$ENV{TINYSMB_DIR}" CACHE PATH "Local clone of pschatzmann/TinySMB")
set(TINYFTP_DIR "$ENV{TINYFTP_DIR}" CACHE PATH "Local clone of pschatzmann/TinyFTP")
if(NOT TINYSMB_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../TinySMB/src/SMB.h)
  set(TINYSMB_DIR ${CMAKE_SOURCE_DIR}/../TinySMB)
endif()
if(NOT TINYFTP_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/../TinyFTP/src/TinyFTP.h)
  set(TINYFTP_DIR ${CMAKE_SOURCE_DIR}/../TinyFTP)
endif()
if(TINYSMB_DIR AND TINYFTP_DIR AND EXISTS ${TINYFTP_DIR}/tests/LoopNetwork.h)
  add_executable(tinysip_storage_test test_main.cpp test_storage.cpp)
  target_include_directories(tinysip_storage_test PRIVATE ${TINYSMB_DIR}/src ${TINYFTP_DIR}/src ${TINYFTP_DIR}/tests)
  target_link_libraries(tinysip_storage_test PRIVATE tinysip_arduino)
  if(TARGET tinysip_desktop_audio)
    target_link_libraries(tinysip_storage_test PRIVATE tinysip_desktop_audio)
  endif()
  add_test(NAME tinysip_storage COMMAND tinysip_storage_test)
else()
  message(STATUS "TinySIP: TinySMB or TinyFTP not found: the storage test is not built")
endif()

# The fuzz tests alone, with AddressSanitizer and UBSan, for long runs (not run by ctest):
#   FUZZ_ITERATIONS=200000 FUZZ_SEED=1 build/tests/tinysip_fuzz
add_executable(tinysip_fuzz test_main.cpp test_fuzz.cpp)
target_link_libraries(tinysip_fuzz PRIVATE tinysip_arduino)
target_compile_options(tinysip_fuzz PRIVATE -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined)
target_link_options(tinysip_fuzz PRIVATE -fsanitize=address,undefined)

# The GUI examples, rendered to a BMP (desktop only, needs TinyMaterialDesign).
# tests/gui_screenshot.cpp includes the unchanged sketch and saves the screen.
# Not run by ctest: the screenshot is inspected by hand.
if(TARGET TinyMaterialDesign)
  set(TINYSIP_SCREENSHOT_CALL "" CACHE STRING "telephone screenshot: user to dial")
  set(TINYSIP_SCREENSHOT_MS 4000 CACHE STRING "GUI screenshot: time in ms")
  find_package(SDL2 REQUIRED)
  add_executable(tinysip_telephone_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5064"
    "CALL_TARGET=\"${TINYSIP_SCREENSHOT_CALL}\""
    "SCREENSHOT_FILE=\"telephone.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  # the settings page with a password entered (masked, then shown by the Show button)
  add_executable(tinysip_telephone_password_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_password_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_password_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE
    "PREFILL_PASSWORD=\"secret123\""
    "SCREENSHOT_FILE=\"telephone-password.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  # the settings page as it is shown on the first start (no configuration yet)
  add_executable(tinysip_telephone_config_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_config_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_config_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE SHOW_CONFIG
    "SCREENSHOT_FILE=\"telephone-config.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  # the contacts page: presence labels of bob and carol (offline unless they register)
  add_executable(tinysip_telephone_contacts_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE SHOW_CONTACTS
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5065"
    "SCREENSHOT_FILE=\"telephone-contacts.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_list_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_list_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_list_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5068"
    "SCREENSHOT_FILE=\"telephone-contacts-list.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_edit_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_edit_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_edit_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_EDIT
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5069"
    "SCREENSHOT_FILE=\"telephone-contacts-edit.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_rename_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_rename_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_rename_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_RENAME
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5076"
    "SCREENSHOT_FILE=\"telephone-contacts-rename.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_store_test ${CMAKE_SOURCE_DIR}/tests/test_main.cpp ${CMAKE_SOURCE_DIR}/tests/test_telephone_store.cpp)
  target_link_libraries(tinysip_telephone_store_test PRIVATE tinysip_arduino TinyMaterialDesign)
if(TARGET tinysip_desktop_audio)  # the speaker and the microphone: MiniAudio
  target_link_libraries(tinysip_telephone_store_test PRIVATE tinysip_desktop_audio)
endif()
  target_compile_definitions(tinysip_telephone_store_test PRIVATE TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE)
  add_test(NAME tinysip_telephone_store COMMAND tinysip_telephone_store_test)

  # one binary for every screen size and page: SCREEN_WIDTH, SCREEN_HEIGHT, TEL_PAGE, TEL_HOOK (environment)
  add_executable(tinysip_telephone_screen_test ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_screen_test PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  if(TARGET tinysip_desktop_audio)  # the ringtone through MiniAudio
    target_link_libraries(tinysip_telephone_screen_test PRIVATE tinysip_desktop_audio)
  endif()
  target_compile_definitions(tinysip_telephone_screen_test PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE TINYSIP_SCREEN_TEST
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5081"
    "SCREENSHOT_FILE=\"telephone-screen.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_choose_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_choose_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_choose_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_NUMBERS CHOOSE_NUMBER
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5080"
    "SCREENSHOT_FILE=\"telephone-contacts-choose.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_incoming_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_incoming_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  if(TARGET tinysip_desktop_audio)  # the ringtone through MiniAudio
    target_link_libraries(tinysip_telephone_incoming_screenshot PRIVATE tinysip_desktop_audio)
  endif()
  target_compile_definitions(tinysip_telephone_incoming_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CALL_INCOMING
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5077"
    "SCREENSHOT_FILE=\"telephone-incoming.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_menu_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_menu_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_menu_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_MENU
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5070"
    "SCREENSHOT_FILE=\"telephone-contacts-menu.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_add_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_add_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_add_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_ADD
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5071"
    "SCREENSHOT_FILE=\"telephone-contacts-add.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_contacts_delete_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_contacts_delete_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_contacts_delete_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE CONTACTS_EDITABLE CONTACTS_DELETE
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5072"
    "SCREENSHOT_FILE=\"telephone-contacts-delete.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  # the log page: the last lines of the SIP log
  add_executable(tinysip_telephone_settings_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_settings_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  target_compile_definitions(tinysip_telephone_settings_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE SHOW_SETTINGS
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5067"
    "SCREENSHOT_FILE=\"telephone-settings.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_telephone_log_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_telephone_log_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  # the telephone sketch uses the desktop board's audio (MiniAudio, from tinysip_desktop_audio)
  if(TARGET tinysip_desktop_audio)
    foreach(t tinysip_telephone_screenshot tinysip_telephone_password_screenshot tinysip_telephone_config_screenshot
            tinysip_telephone_contacts_screenshot tinysip_telephone_contacts_list_screenshot
            tinysip_telephone_contacts_edit_screenshot tinysip_telephone_contacts_rename_screenshot
            tinysip_telephone_choose_screenshot tinysip_telephone_contacts_menu_screenshot
            tinysip_telephone_contacts_add_screenshot tinysip_telephone_contacts_delete_screenshot
            tinysip_telephone_settings_screenshot tinysip_telephone_log_screenshot)
      target_link_libraries(${t} PRIVATE tinysip_desktop_audio)
    endforeach()
  endif()
  target_compile_definitions(tinysip_telephone_log_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_TELEPHONE SHOW_LOG
    "USER=\"alice\"" "PASSWORD=\"alice-secret\"" "LOCAL_PORT=5066"
    "SCREENSHOT_FILE=\"telephone-log.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})

  add_executable(tinysip_server_gui_screenshot ${CMAKE_SOURCE_DIR}/tests/gui_screenshot.cpp)
  target_link_libraries(tinysip_server_gui_screenshot PRIVATE tinysip_arduino TinyMaterialDesign SDL2::SDL2)
  # the desktop board (boards/Desktop.h) always has its audio: MiniAudio
  if(TARGET tinysip_desktop_audio)
    target_link_libraries(tinysip_server_gui_screenshot PRIVATE tinysip_desktop_audio)
  endif()
  target_compile_definitions(tinysip_server_gui_screenshot PRIVATE
    TINYGPU_AUTO_NAMESPACE TINYMD_AUTO_NAMESPACE GUI_SERVER
    TINYSIP_MAX_USERS=64 TINYSIP_MAX_BINDINGS=64 TINYSIP_MAX_SUBSCRIPTIONS=64
    "SCREENSHOT_FILE=\"server-gui.bmp\"" SCREENSHOT_MS=${TINYSIP_SCREENSHOT_MS})
endif()

# Interop clients for Kamailio (tests/interop): the same SipClient sketch, but
# registered at Kamailio on UDP 5080 instead of the TinySIP server.
set(TINYSIP_CLIENT_SKETCH ${CMAKE_SOURCE_DIR}/examples/SipClient/SipClient.ino)
set_source_files_properties(${TINYSIP_CLIENT_SKETCH} PROPERTIES LANGUAGE CXX)
add_executable(tinysip_interop_kamailio_bob ${TINYSIP_CLIENT_SKETCH})
target_compile_options(tinysip_interop_kamailio_bob PRIVATE -x c++)
target_link_libraries(tinysip_interop_kamailio_bob PRIVATE tinysip_arduino)
target_compile_definitions(tinysip_interop_kamailio_bob PRIVATE
  "USER=\"bob\"" "PASSWORD=\"bob-secret\"" LOCAL_PORT=5072 SERVER_PORT=5080 "SIP_SERVER=\"127.0.0.1\"")
add_executable(tinysip_interop_kamailio_alice ${TINYSIP_CLIENT_SKETCH})
target_compile_options(tinysip_interop_kamailio_alice PRIVATE -x c++)
target_link_libraries(tinysip_interop_kamailio_alice PRIVATE tinysip_arduino)
target_compile_definitions(tinysip_interop_kamailio_alice PRIVATE
  "USER=\"alice\"" "PASSWORD=\"alice-secret\"" LOCAL_PORT=5073 SERVER_PORT=5080 "CALL_TARGET=\"bob\"" "SIP_SERVER=\"127.0.0.1\"")

# A scriptable phone for the call tests over the network (tests/call_scenarios.py): not run by ctest
add_executable(tinysip_phone_agent phone_agent.cpp)
target_link_libraries(tinysip_phone_agent PRIVATE tinysip_arduino)
