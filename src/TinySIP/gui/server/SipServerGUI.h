#pragma once
// SipServerGUI: the status screen of a SipServer, drawn with TinyMaterialDesign.
// Tabs at the bottom select the pages:
//
//   Users (default)                  Settings                Info
//   192.168.1.10:5060          [wifi]   SECURITY                SERVER
//            Users                      Authentication  [o]     Domain   192.168.1.10
//   ( (*) alice (101)  10.0.0.5 )        Self registration [ ]   Port     5060
//   ( ( )     bob (102)       )         LOG LEVEL               CAPACITY
//                                       [Error|Warning|Info]      Accounts 2 of 16
//                                                               ACTIVITY
//                                                               Routed 5
//   The status bar (top) shows the address and the Wi-Fi state; it stays visible on every page.
//   The menu button (top right, every page) opens: Reset routed count, Clear log, Shut down.
//
// Usage (see examples/SipServerGUI):
//   App<RGB565> app(board, guiTheme<RGB565>());
//   tinysip::SipServer server;
//   tinysip::SipServerGUI<RGB565> gui(server);
//   void setup() {
//     app.begin();
//     server.begin(udp, 5060, domain);
//     gui.begin(app.screen(), Bounds(0, 0, app.width(), app.height()));
//   }
//   void loop() {
//     server.loop();
//     gui.setWifiConnected(WiFi.status() == WL_CONNECTED);
//     gui.update(millis());
//     app.update();
//   }
//
// The GUI installs the server's registration and routing callbacks, and it
// captures the SIP log (SipLogger) for the Log page; the log is still written to
// Serial. Requires TinyMaterialDesign (and TinyGPU); the header is empty without it.

#include <stddef.h>
#include <stdint.h>
#include <SPI.h>   // display (TinyGPU)
#include <Wire.h>  // touch (TinyGPU)
#include <WiFi.h>
#include <WiFiUdp.h>
#include <SD_MMC.h>  // the storage of the server's data (the board's SD card)

#include <TinyJSON.h>  // the Arduino build finds the library through this include
#include <TinyMaterialDesign.h>
#include "TinySIP/gui/server/AddUserDialog.h"  // the Add user dialog of the menu
#include "TinySIP/gui/client/SipTheme.h"  // guiTheme(): the theme of the screens
#include "TinySIP/gui/client/TelephoneWidgets.h"  // PresenceIcon: the users look like the telephone's contacts

#include <stdio.h>

#include <functional>
#include <string>
#include <vector>

#include "TinySIP/SipLogBuffer.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/server/SipServer.h"
#include "TinySIP/server/SipRecording.h"

// On the desktop we can define the default directory
#if __has_include(<dirent.h>)
#include <dirent.h>
#include <stdlib.h>
#define TINYSIP_GUI_FILES 1
#endif

namespace tinysip {

/**
 * @brief The server status screen.
 *
 * The server status screen: the registered users, the trunk and auto reply
 * settings, and the log.  It also stores the server's data on the SD card (see
 * loadStorage() and saveChanges()). Needs TinyMaterialDesign.
 */
template <typename RGB_T = TINYMD_DEFAULT_RGB_T>
class SipServerGUI {
 public:
  static const int kRows = TINYSIP_MAX_BINDINGS;  // one row per registration; the list scrolls
  static const int kLogLines = 12;  // lines on the log page (the newest at the bottom)
  static const int kLogChars = 40;  // longer lines are cut

  /// Creates the screen for the server.
  explicit SipServerGUI(SipServer& server) : server_(server), ipItem_(""), addUser_(server) {}

  /// Called after the user confirmed "Shut down" (the SIP server is already stopped).
  /// Set it to close the window or restart the board; it may stay empty.
  std::function<void()> onShutdown;

  /// Lays the pages out in area, adds them to the screen and installs the
  /// server callbacks. Call once in setup(), after server.begin().
  void begin(tinymd::Screen<RGB_T>& screen, tinymd::Bounds area) {
    p_screen_ = &screen;
    const int32_t x = area.x;
    const int32_t w = area.w;
    const int32_t margin = 16;
    const int32_t tabH = 48;  // the tab bar at the bottom
    const int32_t barH = tinymd::StatusBar<RGB_T>::kDefaultHeight;
    const int32_t y = area.y + barH;  // the pages start below the status bar
    const int32_t h = area.h - tabH - barH;

    // ---- status bar (top, fixed): the address on the left, Wi-Fi on the right
    statusBar_.bounds = tinymd::Bounds(x, area.y, w, barH);
    statusBar_.clock().setVisible(false);
    statusBar_.bluetooth().setVisible(false);
    statusBar_.battery().setVisible(false);
    statusBar_.wifi().setStrength(4);
    statusBar_.addLeft(ipItem_);
    screen.addFixedWidget(statusBar_);
    const tinymd::Bounds pages(x, y, w, h);
    const int32_t innerW = w - 2 * margin;

    // ---- menu: a button at the top right of every page opens the popover menu
    menuButton_ = tinymd::IconButton<RGB_T>(tinymd::Bounds(x + w - 44, y + 2, 36, 36), tinymd::drawMenu<RGB_T>);
    menuButton_.onClick = [this]() { p_screen_->presentDialog(menu_); };
    screen.addFixedWidget(menuButton_);

    menu_ = tinymd::Menu<RGB_T>(tinymd::Bounds(x + w - 196, y + 44, 184, 4 * 44));
    menuAddUser_ = tinymd::ListItem<RGB_T>(menu_.itemRect(0, 44), "Add user");
    menuAddUser_.onClick = [this]() {
      p_screen_->dismissDialog();
      tabs_.visible = false;  // the keyboard of the dialog takes the place of the tabs
      addUser_.open();
    };
    menu_.addItem(menuAddUser_);
    menuReset_ = tinymd::ListItem<RGB_T>(menu_.itemRect(1, 44), "Reset routed count");
    menuReset_.onClick = [this]() {
      routed_ = 0;
      p_screen_->dismissDialog();
      refresh();
    };
    menu_.addItem(menuReset_);
    menuClear_ = tinymd::ListItem<RGB_T>(menu_.itemRect(2, 44), "Clear log");
    menuClear_.onClick = [this]() {
      logBuffer_.clear();
      p_screen_->dismissDialog();
      refresh();
    };
    menu_.addItem(menuClear_);
    menuShutdown_ = tinymd::ListItem<RGB_T>(menu_.itemRect(3, 44), "Shut down");
    menuShutdown_.onClick = [this]() {
      p_screen_->dismissDialog();
      p_screen_->presentDialog(shutdown_);
    };
    menu_.addItem(menuShutdown_);
    menu_.onOutsideTap = [this]() { p_screen_->dismissDialog(); };

    shutdown_ = tinymd::Dialog<RGB_T>(tinymd::Bounds(x + 16, y + 80, w - 32, 170), "Shut down the server?",
                                      "The SIP server stops and all registrations are dropped.");
    shutdownCancel_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - 220, y + 198, 80, 36), "Cancel",
                                            tinymd::ButtonVariant::kOutlined);
    shutdownCancel_.onClick = [this]() { p_screen_->dismissDialog(); };
    shutdown_.addAction(shutdownCancel_);
    shutdownOk_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - 132, y + 198, 100, 36), "Shut down");
    shutdownOk_.onClick = [this]() {
      p_screen_->dismissDialog();
      shutDown();
    };
    shutdown_.addAction(shutdownOk_);

    // ---- users page
    root_.bounds = pages;
    // laid out like the Contacts page of the telephone: a centered title and one tonal button per
    // account, with the presence icon at its left
    const int32_t rowMargin = kTelephoneMargin;
    const int32_t rowW = w - 2 * rowMargin;
    statusTitle_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + rowMargin, y + 4, rowW, 28), "Users",
                                        tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    statusTitle_.setOnBackground(true);
    root_.addChild(statusTitle_);

    // the rows live in a nested container below the title: when there are
    // more accounts than fit, the list scrolls (drag it with the finger)
    list_.bounds = tinymd::Bounds(x, y + 40, w, h - 40);
    root_.addChild(list_);
    for (int32_t r = 0; r < kRows; r++) {
      const int32_t rowTop = y + 40 + r * 32;
      rows_[r] = tinymd::Button<RGB_T>(tinymd::Bounds(x + rowMargin, rowTop, rowW, 28), "",
                                       tinymd::ButtonVariant::kTonal);
      rows_[r].onClick = [this, r]() {
        if (rowUsers_[r].length() == 0) return;
        tabs_.visible = false;
        addUser_.openEdit(rowUsers_[r], server_.extensionOf(rowUsers_[r]));
      };
      list_.addChild(rows_[r]);
      rowIcons_[r].bounds = tinymd::Bounds(x + rowMargin + 12, rowTop + 6, 16, 16);
      rowIcons_[r].visible = false;
      list_.addChild(rowIcons_[r]);
    }

    // ---- settings page
    // the Settings title stays on the screen; the settings below it scroll
    pages_ = pages;
    settingsPage_.bounds = pages;
    // the Add user dialog takes the whole window below the status bar: its keyboard is at the bottom edge
    addUser_.begin(screen, tinymd::Bounds(x, y, w, area.h - barH));
    addUser_.onAdded = [this]() { refresh(); };
    addUser_.onEdited = [this]() { refresh(); };
    addUser_.onDeleted = [this]() { refresh(); };
    addUser_.onClose = [this]() {
      tabs_.visible = true;  // the tabs are hidden while the dialog is open
      refresh();
    };
    settingsPage_.addChild(newTitle("Settings", x, y, w));
    settingsPage_.addChild(newDivider(x, y + 40, w));
    settings_.bounds = tinymd::Bounds(x, y + 44, w, h - 44);
    settingsPage_.addChild(settings_);
    settings_.addChild(newSection("SECURITY", x + margin, y + 48, innerW));

    authRow_ = tinymd::SwitchRow<RGB_T>("Authentication");
    authRow_.bounds = tinymd::Bounds(x + margin, y + 62, innerW, 32);
    authRow_.onChange = [this](bool on) {
      server_.setAuthRequired(on);
      if (!on) server_.setSelfRegistration(false);  // needs authentication
      refresh();
    };
    settings_.addChild(authRow_);

    selfRow_ = tinymd::SwitchRow<RGB_T>("Self registration");
    selfRow_.bounds = tinymd::Bounds(x + margin, y + 98, innerW, 32);
    selfRow_.onChange = [this](bool on) {
      server_.setSelfRegistration(on);
      refresh();
    };
    settings_.addChild(selfRow_);
    settings_.addChild(newLabel(tinymd::Bounds(x + margin, y + 134, innerW, 16), tinymd::TypographyRole::kLabel,
                                 tinymd::TextAlign::kStart, "Self registration needs authentication."));

    settings_.addChild(newDivider(x, y + 152, w));
    settings_.addChild(newSection("LOG LEVEL", x + margin, y + 160, innerW));
    levels_ = tinymd::SegmentedButton<RGB_T>(tinymd::Bounds(x + margin, y + 178, innerW, 28));
    levels_.addSegment("Error");
    levels_.addSegment("Warning");
    levels_.addSegment("Info");
    levels_.onChange = [this](uint32_t mask) {
      static const SipLogLevel order[] = {SipLogLevel::Error, SipLogLevel::Warn, SipLogLevel::Info};
      for (int i = 0; i < 3; i++) {
        if (mask & (1u << i)) SipLogger::logger.setLevel(order[i]);
      }
      refresh();
    };
    settings_.addChild(levels_);

    // ---- trunk and extensions: calls to the provider's number, the extension digits, the receptionist
    settings_.addChild(newSection("TRUNK AND EXTENSIONS", x + margin, y + 216, innerW));
    trunkServerField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 234, innerW, 40), "Trunk server",
                                                 "IP:port, empty: no trunk");
    trunkNumberField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 280, innerW, 40), "Trunk number",
                                                 "+4930111");
    trunkUserField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 326, innerW, 40), "Trunk user",
                                               "account at the provider");
    trunkPasswordField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 372, innerW, 40),
                                                   "Trunk password", "password");
    trunkPasswordField_.setPasswordMode(true);
    extensionField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 418, innerW, 40),
                                               "Extension digits", "1 to 8");
    extensionField_.setInputType(tinymd::InputType::kNumber);
    extensionField_.setText("3");
    receptionistField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, y + 464, innerW, 40), "Receptionist",
                                                  "user name, takes the other calls");
    trunkApply_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin, y + 512, innerW, 32), "Apply",
                                        tinymd::ButtonVariant::kFilled);
    trunkApply_.onClick = [this]() { applyTrunk(); };
    trunkStatus_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 548, innerW, 14),
                                        "No trunk: calls to other numbers are rejected.",
                                        tinymd::TypographyRole::kLabel, tinymd::TextAlign::kStart);
    trunkStatus_.setOnBackground(true);
    settings_.addChild(trunkServerField_);
    settings_.addChild(trunkNumberField_);
    settings_.addChild(trunkUserField_);
    settings_.addChild(trunkPasswordField_);
    settings_.addChild(extensionField_);
    settings_.addChild(receptionistField_);
    settings_.addChild(trunkApply_);
    settings_.addChild(trunkStatus_);

    // ---- auto reply recording: a WAV file (8 kHz, 16 bit) that the callers hear
    settings_.addChild(newSection("AUTO REPLY RECORDING", x + margin, y + 580, innerW));
    recordingLabel_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 598, innerW, 16),
                                           "No recording: callers are asked for the extension only",
                                           tinymd::TypographyRole::kBody, tinymd::TextAlign::kStart);
    recordingLabel_.setOnBackground(true);
    const int32_t halfW = (innerW - 8) / 2;
    chooseRecording_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin, y + 620, halfW, 32), "Choose file",
                                             tinymd::ButtonVariant::kOutlined);
    chooseRecording_.onClick = [this]() { openRecordingDialog(); };
    clearRecording_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin + halfW + 8, y + 620, halfW, 32), "Clear",
                                            tinymd::ButtonVariant::kOutlined);
    clearRecording_.onClick = [this]() { clearRecording(); };
    settings_.addChild(recordingLabel_);
    settings_.addChild(chooseRecording_);
    settings_.addChild(clearRecording_);

    // the scroll range: a field can always be moved to the top of the page (above the keyboard)
    const int32_t tailY = receptionistField_.bounds.y - 8 + settings_.bounds.h;
    settings_.addChild(newLabel(tinymd::Bounds(x, tailY, 1, 1), tinymd::TypographyRole::kLabel,
                                tinymd::TextAlign::kStart, ""));

    // the keyboard is an overlay at the bottom of the page; the field being edited scrolls above it
    keyboard_ = tinymd::Keyboard<RGB_T>(tinymd::Bounds(x, y + h - kKeyboardH, w, kKeyboardH));
    screen.addFixedWidget(keyboard_);
    manageField(trunkServerField_);
    manageField(trunkNumberField_);
    manageField(trunkUserField_);
    manageField(trunkPasswordField_);
    manageField(extensionField_);
    manageField(receptionistField_);


    // ---- info page
    info_.bounds = pages;
    info_.addChild(newTitle("Info", x, y, w));
    info_.addChild(newDivider(x, y + 40, w));
    info_.addChild(newSection("SERVER", x + margin, y + 48, innerW));
    for (int32_t r = 0; r < 2; r++) {
      infoRows_[r] = tinymd::KeyValueRow<RGB_T>();
      infoRows_[r].bounds = tinymd::Bounds(x + margin, y + 64 + r * 22, innerW, 22);
      info_.addChild(infoRows_[r]);
    }
    info_.addChild(newSection("CAPACITY", x + margin, y + 116, innerW));
    for (int32_t r = 2; r < 5; r++) {
      infoRows_[r] = tinymd::KeyValueRow<RGB_T>();
      infoRows_[r].bounds = tinymd::Bounds(x + margin, y + 132 + (r - 2) * 22, innerW, 22);
      info_.addChild(infoRows_[r]);
    }
    info_.addChild(newSection("ACTIVITY", x + margin, y + 204, innerW));
    infoRows_[5] = tinymd::KeyValueRow<RGB_T>();
    infoRows_[5].bounds = tinymd::Bounds(x + margin, y + 220, innerW, 22);
    info_.addChild(infoRows_[5]);

    // ---- log page: the last lines of the SIP log, the level is in the header
    log_.bounds = pages;
    logTitle_ = newTitle("Log", x, y, w);
    log_.addChild(logTitle_);
    log_.addChild(newDivider(x, y + 40, w));
    for (int32_t r = 0; r < kLogLines; r++) {
      logRows_[r] = newLabel(tinymd::Bounds(x + margin, y + 46 + r * 15, innerW, 14),
                              tinymd::TypographyRole::kLabel, tinymd::TextAlign::kStart);
      log_.addChild(logRows_[r]);
    }
    SipLogger::logger.setOutput(logBuffer_);

    // ---- tab bar: selects the page
    tabs_ = tinymd::TabBar<RGB_T>(tinymd::Bounds(x, y + h, w, tabH));
    tabs_.addTab("Users");
    tabs_.addTab("Settings");
    tabs_.addTab("Info");
    tabs_.addTab("Log");
    tabs_.onChange = [this](int index) { showPage(index); };

    server_.onRegistration([this](const String& user, bool registered, IPAddress ip, uint16_t port) {
      onRegistration(user, registered, ip, port);
    });
    server_.onRouted([this](const String& method, const String& fromUser, const String& toUser) {
      onRouted(method, fromUser, toUser);
    });

    screen.addWidget(root_);
    screen.addWidget(settingsPage_);
    screen.addWidget(info_);
    screen.addWidget(log_);
    screen.addWidget(tabs_);
    showPage(0);
  }

  /// The Wi-Fi state in the status bar (call it from loop(), e.g. with WiFi.status())
  void setWifiConnected(bool connected) { statusBar_.wifi().setConnected(connected); }

  /// Refreshes the labels once a second (subscriptions and registrations change
  /// without a callback). Call from loop() with millis().
  /// Also saves what changed (see saveChanges()).
  void update(uint32_t nowMs) {
    if (nowMs - lastRefreshMs_ >= 1000) refresh();
    saveChanges();
  }

  /// Reads the settings and the accounts from the SD card at start. Without a users file, the accounts
  /// come from defaultUsers (a JSON document, see SipServer::loadUsers) and that document is written.
  /// Call once, after the server began and before the GUI shows its data.
  void loadStorage(const char* defaultUsers, size_t defaultLength) {
    openStorage();
    loadSettings();
    String users;
    if (readStorageFile(USERS_FILE, users)) {
      if (!server_.loadUsers(users)) {
        SIP_LOG_ERROR("SipServerGUI", "bad users file");
      } else if (users.indexOf("\"password\"") >= 0) {
        saveAccounts();  // a file written by hand (or by an older version): the passwords become digests
      }
    } else {
      if (!server_.loadUsers(defaultUsers, defaultLength)) SIP_LOG_ERROR("SipServerGUI", "bad user document");
      saveAccounts();
    }
    savedAuthRequired_ = server_.isAuthRequired();
    savedSelfRegistration_ = server_.isSelfRegistration();
    savedUserCount_ = server_.userCount();
    savedUserVersion_ = server_.userVersionNumber();
    savedRegistrationVersion_ = server_.directoryVersionNumber();
    // the text messages for users that are offline are kept in their file only (they survive a restart)
    if (storageOpen_ && messages_.begin()) server_.setMessageStore(messages_);
  }

  /// Saves what changed since the last save: the switches when they change, the accounts when their
  /// number changes (also the ones of self-registration), and the registrations when one comes, leaves
  /// or expires. The registrations are written for reference; loadStorage() does not restore them.
  /// The stored text messages are written by their store (SipFileMessageStore) each time they change.
  void saveChanges() {
    if (server_.isAuthRequired() != savedAuthRequired_ || server_.isSelfRegistration() != savedSelfRegistration_) {
      saveSettings();
    }
    if (server_.userVersionNumber() != savedUserVersion_) saveAccounts();
    if (server_.directoryVersionNumber() != savedRegistrationVersion_) saveRegistrations();
  }

  /// Shows one page: 0 users, 1 settings, 2 info, 3 log
  void showPage(int index) {
    root_.visible = index == 0;
    settingsPage_.visible = index == 1;
    keyboard_.hide();
    info_.visible = index == 2;
    log_.visible = index == 3;
    tabs_.setSelectedIndex(index);
    refresh();
  }

  /// Opens the menu, as the menu button does (also used by the screenshot driver)
  void showMenu() {
    if (p_screen_) p_screen_->presentDialog(menu_);
  }

  /// Opens the settings page with trunk field `index` in edit mode (0 trunk server .. 5 receptionist),
  /// as tapping the field does (also used by the screenshot driver)
  void editTrunkField(int index) {
    showPage(1);
    tinymd::TextField<RGB_T>* fields[] = {&trunkServerField_,  &trunkNumberField_, &trunkUserField_,
                                          &trunkPasswordField_, &extensionField_, &receptionistField_};
    if (index >= 0 && index < 6 && fields[index]->onFocus) fields[index]->onFocus();
  }

  /// The file system of the recording: the entries of a folder and the bytes of a file. The defaults
  /// use the C library (desktop, or a board with a mounted file system); a sketch can replace them.
  std::function<std::vector<tinymd::FileEntry>(const std::string& dir)> listDirectory = listDirectoryDefault;
  std::function<bool(const std::string& path, std::vector<uint8_t>& data)> readFile = readFileDefault;

  /// Loads the recording of the auto reply from a WAV, MP3 or AAC file (decoded and converted to
  /// 8 kHz mono, see SipRecording) and gives it to the server. Returns false, and says why on the
  /// settings page, if the file cannot be used.
  bool loadRecording(const std::string& path) {
    std::vector<uint8_t> data;
    std::vector<int16_t> pcm;
    String error;
    bool ok = false;
    if (!readFile || !readFile(path, data)) {
      error = "cannot read the file";
    } else {
      ok = tinysip::SipRecording::decode(data.data(), data.size(), pcm, error);
    }
    if (!ok) {
      const std::string text = "Not used: " + std::string(error.c_str());
      recordingLabel_.setText(text.c_str());
      SIP_LOG_WARN("SipServerGUI", "recording " + String(path.c_str()) + ": " + error);
      return false;
    }
    recording_.swap(pcm);
    recordingName_ = baseName(path);
    server_.setAutoReplyRecording(recording_.data(), recording_.size());
    char text[96];
    snprintf(text, sizeof(text), "%s, %.1f s", recordingName_.c_str(),
             recording_.size() / static_cast<double>(SipRecording::RATE));
    recordingLabel_.setText(text);
    SIP_LOG_INFO("SipServerGUI", "recording " + String(text));
    return true;
  }

  /// Removes the recording: the callers are only asked for the extension
  void clearRecording() {
    recording_.clear();
    recording_.shrink_to_fit();
    recordingName_.clear();
    server_.setAutoReplyRecording(nullptr, 0);
    recordingLabel_.setText("No recording: callers are asked for the extension only");
  }

  /// Opens the Choose file dialog for the recording (WAV, MP3 or AAC files)
  void openRecordingDialog() {
    if (!p_screen_) return;
    recordingDialog_.setTheme(p_screen_->theme());
    recordingDialog_.listDirectory = listDirectory;
    recordingDialog_.onSelect = [this](const std::string& path) {
      p_screen_->dismissDialog();
      loadRecording(path);
    };
    recordingDialog_.onCancel = [this]() { p_screen_->dismissDialog(); };
    recordingDialog_.open(tinymd::Bounds(pages_.x + 8, pages_.y + 8, pages_.w - 16, pages_.h - 16),
                          "Choose recording", homeDirectory(), ".wav,.mp3,.aac");
    p_screen_->presentDialog(recordingDialog_.panel());
  }

  /// Opens the shut-down confirmation, as the menu's "Shut down" item does
  void showShutdown() {
    if (p_screen_) p_screen_->presentDialog(shutdown_);
  }

  /// Number of requests routed since the start or the last Reset
  uint32_t routedCount() const { return routed_; }

 private:
  /**
   * @brief A row of the users list.
   *
   * A row of the users list of the server screen: the user name and the address
   * it registered from.  A user that is not registered is shown as offline.
   */
  struct Entry {
    bool used = false;
    std::string user;
    std::string address;
  };

  // ---- widget helpers: one look for all pages. They return widgets from the pools
  // below, so the page can keep them after the call (Container::addChild keeps a reference).

  tinymd::Label<RGB_T>& newLabel(tinymd::Bounds bounds, tinymd::TypographyRole role, tinymd::TextAlign align,
                                 const char* text = "") {
    tinymd::Label<RGB_T>& label = labels_[labelCount_++];
    label = tinymd::Label<RGB_T>(bounds, text, role, align);
    label.setOnBackground(true);
    return label;
  }

  tinymd::Label<RGB_T>& newTitle(const char* text, int32_t x, int32_t y, int32_t w) {
    return newLabel(tinymd::Bounds(x + 16, y + 8, w - 32, 28), tinymd::TypographyRole::kTitle,
                    tinymd::TextAlign::kStart, text);
  }

  tinymd::Label<RGB_T>& newSection(const char* text, int32_t x, int32_t y, int32_t w) {
    return newLabel(tinymd::Bounds(x, y, w, 14), tinymd::TypographyRole::kLabel, tinymd::TextAlign::kStart, text);
  }

  tinymd::Divider<RGB_T>& newDivider(int32_t x, int32_t y, int32_t w) {
    tinymd::Divider<RGB_T>& divider = dividers_[dividerCount_++];
    divider = tinymd::Divider<RGB_T>(tinymd::Bounds(x, y, w, 1));
    return divider;
  }

  // ---- files (the defaults of listDirectory and readFile)

  static std::string homeDirectory() {
#ifdef TINYSIP_GUI_FILES
    const char* home = getenv("HOME");
    if (home) return home;
#endif
    return "/";
  }

  static std::string baseName(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
  }

  static std::vector<tinymd::FileEntry> listDirectoryDefault(const std::string& dir) {
    std::vector<tinymd::FileEntry> out;
#ifdef TINYSIP_GUI_FILES
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (struct dirent* e = readdir(d)) {
      const std::string name = e->d_name;
      if (name == "." || name == "..") continue;
      out.push_back(tinymd::FileEntry{name, e->d_type == DT_DIR});
    }
    closedir(d);
#else
    (void)dir;
#endif
    return out;
  }

  static bool readFileDefault(const std::string& path, std::vector<uint8_t>& data) {
#ifdef TINYSIP_GUI_FILES
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[1024];
    size_t n = 0;
    while (data.size() < 4u * 1024 * 1024 && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
      data.insert(data.end(), buf, buf + n);
    }
    fclose(f);
    return true;
#else
    (void)path;
    (void)data;
    return false;
#endif
  }

  // ---- trunk settings

  static constexpr int32_t kKeyboardH = 120;

  /// A field that gets the keyboard also scrolls the settings page so that it stays above the keyboard
  void manageField(tinymd::TextField<RGB_T>& field) {
    keyboard_.manage(field);
    auto showKeyboard = field.onFocus;
    field.onFocus = [this, &field, showKeyboard]() {
      showKeyboard();
      settings_.scrollToChild(field, 8);
    };
  }

  /// Applies the trunk fields. Nothing changes unless all of them are valid.
  void applyTrunk() {
    keyboard_.hide();
    String server(trunkServerField_.text().c_str());
    server.trim();
    String number(trunkNumberField_.text().c_str());
    number.trim();
    String user(trunkUserField_.text().c_str());
    user.trim();
    String password(trunkPasswordField_.text().c_str());
    password.trim();
    String extension(extensionField_.text().c_str());
    extension.trim();
    String receptionist(receptionistField_.text().c_str());
    receptionist.trim();

    const long digits = extension.toInt();
    if (extension.length() == 0 || digits < 1 || digits > 8) {
      trunkStatus_.setText("Extension digits: 1 to 8");
      return;
    }
    IPAddress ip;
    uint16_t trunkPort = TINYSIP_DEFAULT_PORT;
    String host;
    if (server.length()) {
      const int colon = server.indexOf(':');
      host = colon < 0 ? server : server.substring(0, colon);
      if (colon >= 0) trunkPort = static_cast<uint16_t>(server.substring(colon + 1).toInt());
      if (!ip.fromString(host.c_str()) || trunkPort == 0) {
        trunkStatus_.setText("Trunk server: an IP address, e.g. 192.168.1.20:5060");
        return;
      }
    }

    if (server.length()) {
      server_.setTrunk(ip, trunkPort, user, password);
    } else {
      server_.clearTrunk();
    }
    server_.setTrunkNumber(number);
    server_.setExtensionLength(static_cast<size_t>(digits));
    server_.setReceptionist(receptionist);

    String text;
    if (server.length()) {
      text = "Trunk " + host + ":" + String(trunkPort);
    } else {
      text = "No trunk: calls to other numbers are rejected.";
    }
    text += server_.hasAutoAttendant() ? ". Auto reply on." : ". Auto reply off.";
    trunkStatus_.setText(text.c_str());
    refresh();
  }

  // ---- server events

  void onRegistration(const String& user, bool registered, IPAddress ip, uint16_t port) {
    const std::string name = user.c_str();
    Entry* match = nullptr;
    Entry* freeSlot = nullptr;
    for (auto& e : entries_) {
      if (e.used && e.user == name) match = &e;
      if (!e.used && !freeSlot) freeSlot = &e;
    }
    if (registered) {
      Entry* slot = match ? match : freeSlot;  // a full list keeps the users it has
      if (slot) {
        String address = ip.toString() + ":" + String(port);
        slot->used = true;
        slot->user = name;
        slot->address = address.c_str();
      }
    } else if (match) {
      match->used = false;
    }
    refresh();
  }

  void onRouted(const String& method, const String& fromUser, const String& toUser) {
    routed_++;  // the request itself is in the log (SipServer logs it at Info)
    refresh();
  }

  /// Text of all pages
  void refresh() {
    char text[96];
    lastRefreshMs_ = millis();

    snprintf(text, sizeof(text), "%s : %u", server_.domainName().c_str(), (unsigned)server_.listenPort());
    ipItem_.setText(text);

    // one row per account, packed from the top: the registered ones show their address, the others
    // "offline". The hidden rows do not count for the scroll height, so the list only scrolls when
    // the accounts do not fit
    int shown = 0;
    const size_t accounts = server_.userCount();
    for (size_t i = 0; i < accounts && shown < kRows; i++) {
      const String account = server_.userNameAt(i);
      const std::string name = account.c_str();
      const Entry* online = nullptr;
      for (const auto& e : entries_) {
        if (e.used && e.user == name) online = &e;
      }
      // the name, the number the server assigned (its extension) and the address of the registration,
      // e.g. "alice (101)  10.0.0.5"; the presence icon is filled while the account is registered
      const String number = server_.extensionOf(account);
      std::string label = number.length() ? name + " (" + number.c_str() + ")" : name;
      if (online) label += "  " + online->address;
      rows_[shown].setLabel(label.c_str());
      rows_[shown].enabled = true;
      rowUsers_[shown] = account;
      rows_[shown].visible = true;
      rowIcons_[shown].online = online != nullptr;
      rowIcons_[shown].visible = true;
      shown++;
    }
    if (shown == 0) {
      rows_[0].setLabel("No users");
      rows_[0].enabled = false;
      rowUsers_[0] = String();
      rows_[0].visible = true;
      rowIcons_[0].visible = false;
      shown = 1;
    }
    for (int32_t r = shown; r < kRows; r++) {
      rowUsers_[r] = String();
      rows_[r].visible = false;
      rowIcons_[r].visible = false;
    }

    authRow_.setValue(server_.isAuthRequired());
    selfRow_.setValue(server_.isSelfRegistration());
    selfRow_.enabled = server_.isAuthRequired();

    // Error 1, Warning 2, Info 3; a more detailed level (Debug, Trace) shows as Info
    const int level = static_cast<int>(SipLogger::logger.level());
    levels_.setSelected(0, level <= 1);
    levels_.setSelected(1, level == 2);
    levels_.setSelected(2, level >= 3);

    infoRows_[0].setValue(server_.domainName().c_str());
    infoRows_[0].setCaption("Domain");
    snprintf(text, sizeof(text), "%u", (unsigned)server_.listenPort());
    infoRows_[1].setCaption("Port");
    infoRows_[1].setValue(text);
    snprintf(text, sizeof(text), "%u of %u", (unsigned)server_.userCount(), (unsigned)TINYSIP_MAX_USERS);
    infoRows_[2].setCaption("Accounts");
    infoRows_[2].setValue(text);
    snprintf(text, sizeof(text), "%u of %u", (unsigned)server_.bindingCount(), (unsigned)TINYSIP_MAX_BINDINGS);
    infoRows_[3].setCaption("Registrations");
    infoRows_[3].setValue(text);
    snprintf(text, sizeof(text), "%u of %u", (unsigned)server_.subscriptionCount(),
             (unsigned)TINYSIP_MAX_SUBSCRIPTIONS);
    infoRows_[4].setCaption("Subscriptions");
    infoRows_[4].setValue(text);
    snprintf(text, sizeof(text), "%u", (unsigned)routed_);
    infoRows_[5].setCaption("Requests routed");
    infoRows_[5].setValue(text);

    const auto& lines = logBuffer_.lines();
    for (int32_t r = 0; r < kLogLines; r++) {
      logRows_[r].setText(r < static_cast<int32_t>(lines.size()) ? lines[r].c_str() : "");
    }
    snprintf(text, sizeof(text), "Level %s", SipLogger::name(SipLogger::logger.level()));
    logTitle_.setText("Log");
    statusTitle_.setText(stopped_ ? "Server stopped" : "Users");

    if (p_screen_) p_screen_->invalidate();
  }

  // ---- storage: the four JSON files of the server's data (see the server example)

  static constexpr const char* SETTINGS_FILE = "/server-settings.json";
  static constexpr const char* USERS_FILE = "/server-users.json";
  static constexpr const char* REGISTRATIONS_FILE = "/server-registrations.json";
  static constexpr const char* MESSAGES_FILE = "/server-messages.json";

  void openStorage() {
    if (storageOpen_) return;
    storageOpen_ =   SD_MMC.begin("/sdcard", true);
    if (!storageOpen_) SIP_LOG_ERROR("SipServerGUI", "SD card not available: the data is not saved");
  }

  // the whole file as text; false when it does not exist
  bool readStorageFile(const char* path, String& text) {
    if (!SD_MMC.exists(path)) return false;
    File file = SD_MMC.open(path, "r");
    if (!file) return false;
    text = file.readString();
    file.close();
    return true;
  }

  void loadSettings() {
    String text;
    if (!readStorageFile(SETTINGS_FILE, text)) {
      saveSettings();
      return;
    }
    if (!server_.loadSettings(text.c_str(), text.length())) {
      SIP_LOG_ERROR("SipServerGUI", "settings file malformed: the defaults of the sketch are used");
    }
  }

  void saveSettings() {
    File file = SD_MMC.open(SETTINGS_FILE, "w");
    if (!file) return;
    server_.saveSettings(file);
    savedAuthRequired_ = server_.isAuthRequired();
    savedSelfRegistration_ = server_.isSelfRegistration();
    file.close();
  }

  void saveAccounts() {
    File file = SD_MMC.open(USERS_FILE, "w");
    if (!file) return;
    server_.saveUsers(file);
    savedUserCount_ = server_.userCount();
    savedUserVersion_ = server_.userVersionNumber();
    file.close();
  }

  void saveRegistrations() {
    File file = SD_MMC.open(REGISTRATIONS_FILE, "w");
    if (!file) return;
    server_.saveBindings(file);
    savedRegistrationVersion_ = server_.directoryVersionNumber();
    file.close();
  }

  bool storageOpen_ = false;
  bool savedAuthRequired_ = false;  // the values at the last save
  bool savedSelfRegistration_ = false;
  size_t savedUserCount_ = 0;
  uint32_t savedUserVersion_ = 0;
  SipFileMessageStore<decltype(SD_MMC)> messages_{SD_MMC, MESSAGES_FILE};  // the stored text messages
  uint32_t savedRegistrationVersion_ = 0;

  SipServer& server_;
  tinymd::Screen<RGB_T>* p_screen_ = nullptr;
  uint32_t lastRefreshMs_ = 0;

  // pools of the labels and dividers of the pages
  static constexpr int kLabelSlots = 32;
  static constexpr int kDividerSlots = 12;
  tinymd::Label<RGB_T> labels_[kLabelSlots];
  tinymd::Divider<RGB_T> dividers_[kDividerSlots];
  int labelCount_ = 0;
  int dividerCount_ = 0;

  // status bar: the address and the Wi-Fi state, on every page
  tinymd::StatusBar<RGB_T> statusBar_;
  tinymd::StatusIconItem<RGB_T> ipItem_;

  // menu (on every page) and its confirmation dialog
  void shutDown() {
    server_.end();
    stopped_ = true;
    if (onShutdown) onShutdown();
    refresh();
  }
  tinymd::IconButton<RGB_T> menuButton_;
  tinymd::Menu<RGB_T> menu_;
  tinymd::ListItem<RGB_T> menuAddUser_;
  tinymd::ListItem<RGB_T> menuReset_;
  tinymd::ListItem<RGB_T> menuClear_;
  AddUserDialog<RGB_T> addUser_;  // the Add user dialog of the menu
  tinymd::ListItem<RGB_T> menuShutdown_;
  tinymd::Dialog<RGB_T> shutdown_;
  tinymd::Button<RGB_T> shutdownOk_;
  tinymd::Button<RGB_T> shutdownCancel_;
  bool stopped_ = false;

  // users page
  tinymd::Container<RGB_T> root_;
  tinymd::Label<RGB_T> statusTitle_;
  tinymd::Container<RGB_T> list_;  // scrolls the registered users
  tinymd::Button<RGB_T> rows_[kRows];
  PresenceIcon<RGB_T> rowIcons_[kRows];  // filled while the account is registered
  String rowUsers_[kRows];

  // settings page
  tinymd::Container<RGB_T> settingsPage_;  // the title of the page (not scrolled)
  tinymd::Container<RGB_T> settings_;      // the settings below the title (scrolled)
  tinymd::SwitchRow<RGB_T> authRow_;
  tinymd::SwitchRow<RGB_T> selfRow_;
  tinymd::SegmentedButton<RGB_T> levels_;
  tinymd::TextField<RGB_T> trunkServerField_;
  tinymd::TextField<RGB_T> trunkNumberField_;
  tinymd::TextField<RGB_T> trunkUserField_;
  tinymd::TextField<RGB_T> trunkPasswordField_;
  tinymd::TextField<RGB_T> extensionField_;
  tinymd::TextField<RGB_T> receptionistField_;
  tinymd::Button<RGB_T> trunkApply_;
  tinymd::Label<RGB_T> trunkStatus_;
  tinymd::Keyboard<RGB_T> keyboard_;
  tinymd::Label<RGB_T> recordingLabel_;
  tinymd::Button<RGB_T> chooseRecording_;
  tinymd::Button<RGB_T> clearRecording_;
  tinymd::FileDialog<RGB_T> recordingDialog_;
  std::vector<int16_t> recording_;  // the samples the server plays (see setAutoReplyRecording)
  std::string recordingName_;
  tinymd::Bounds pages_ = tinymd::Bounds(0, 0, 0, 0);  // the area of the pages (below the status bar)

  // info page
  tinymd::Container<RGB_T> info_;
  tinymd::KeyValueRow<RGB_T> infoRows_[6];

  // log page
  tinymd::Container<RGB_T> log_;
  tinymd::Label<RGB_T> logTitle_;
  tinymd::Label<RGB_T> logRows_[kLogLines];
  SipLogBuffer logBuffer_{kLogLines, kLogChars};

  tinymd::TabBar<RGB_T> tabs_;

  Entry entries_[kRows];
  uint32_t routed_ = 0;
};

}  // namespace tinysip

