#pragma once
// The settings page: the user, the password (shown as '*' until Show is tapped) and the server's address
// (empty: the server is found by mDNS). Cancel returns to the phone (only when the configuration is complete),
// Save applies it. The on-screen keyboard replaces the buttons while a field is edited.

#include <stddef.h>
#include <stdint.h>
#include <cctype>
#include <string>

#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief The settings page of the phone.
 *
 * The settings page: the user, the password and the server of the phone, with
 * the on-screen keyboard for the fields.
 */
template <typename RGB_T>
class SettingsPage {
 public:
  /// The page: TelephoneGUI adds it to the screen
  tinymd::Container<RGB_T> view;

  /// Creates the page on the telephone's context.
  explicit SettingsPage(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the page in pages
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    const int32_t margin = kTelephoneMargin;
    const int32_t fieldH = 32;
    const int32_t fieldGap = 36;
    const int32_t fieldsY = y + 40;
    const int32_t buttonsY = fieldsY + 2 * fieldGap + fieldH + 8;  // below the last field
    waitY_ = buttonsY + 40;
    const int32_t halfW = (w - margin * 3) / 2;
    // the keyboard replaces the buttons while typing: at the bottom of the page, the fields above it
    const int32_t keyboardRowH = keyboardRowHeight(h, fieldsY - y + 2 * fieldGap + fieldH + 4);
    const int32_t keyboardY = y + h - 5 * keyboardRowH;
    view.bounds = pages;
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 4, w - 2 * margin, 32), "Settings",
                                  tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    title_.setOnBackground(true);
    view.addChild(title_);
    userField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, fieldsY, w - 2 * margin, fieldH), "User",
                                          "sip user name");
    const int32_t toggleW = 64;
    passwordField_ = tinymd::TextField<RGB_T>(
        tinymd::Bounds(x + margin, fieldsY + fieldGap, w - 3 * margin - toggleW, fieldH), "Password", "password");
    passwordField_.setPasswordMode(true);  // shown as '*' until the user asks to see it
    showPassword_ = tinymd::Button<RGB_T>(
        tinymd::Bounds(x + w - margin - toggleW, fieldsY + fieldGap, toggleW, fieldH), "Show",
        tinymd::ButtonVariant::kText);
    showPassword_.onClick = [this]() { togglePasswordVisible(); };
    view.addChild(showPassword_);
    serverField_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, fieldsY + 2 * fieldGap, w - 2 * margin, fieldH),
                                            "Server", "empty: find by mDNS");
    view.addChild(userField_);
    view.addChild(passwordField_);
    view.addChild(serverField_);
    cancel_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin, buttonsY, halfW, 32), "Cancel",
                                    tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() {
      if (ctx_.cancelSettings) {
        ctx_.cancelSettings();
      } else {
        ctx_.showPage(0);
      }
    };
    save_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + 2 * margin + halfW, buttonsY, halfW, 32), "Save",
                                  tinymd::ButtonVariant::kFilled);
    save_.onClick = [this]() { save(); };
    view.addChild(cancel_);
    view.addChild(save_);
    waitingLabel_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, waitY_, w - 2 * margin, 24), "",
                       tinymd::TypographyRole::kLabel, tinymd::TextAlign::kCenter);
    waitingLabel_.visible = false;
    waitingLabel_.setOnBackground(true);
    view.addChild(waitingLabel_);
    keyboard_ = tinymd::Keyboard<RGB_T>(tinymd::Bounds(x, keyboardY, w, 5 * keyboardRowH));
    keyboard_.manage(userField_);
    keyboard_.manage(passwordField_);
    keyboard_.manage(serverField_);
    view.addChild(keyboard_);
  }

  /// Shows the page with the configuration in use (the password hidden)
  void show() {
    setPasswordVisible(false);
    fill();
    ctx_.showPage(2);
  }

  /// The fields show the configuration in use. Tabs keep what was typed, but a configuration that is
  /// applied (Save, applyConfig) replaces it.
  void fill() {
    const PhoneConfig& cfg = ctx_.state.config;
    userField_.setText(cfg.user.c_str());
    passwordField_.setText(cfg.password.c_str());
    serverField_.setText(cfg.server.c_str());
    cancel_.enabled = cfg.isComplete();  // the phone is useless without a configuration
  }

  /// Hides the on-screen keyboard (when another page is shown)
  void hideKeyboard() { keyboard_.hide(); }

  /// Waiting mode while server is discovered in the background.
  void setWaiting(bool waiting) {
    waiting_ = waiting;
    userField_.enabled = !waiting;
    passwordField_.enabled = !waiting;
    serverField_.enabled = !waiting;
    showPassword_.enabled = !waiting;
    save_.enabled = !waiting;
    cancel_.enabled = true;
    waitingLabel_.visible = waiting;
    spinIndex_ = 0;
    lastSpinMs_ = 0;
    waitingLabel_.setText(waiting ? "Waiting for SIP server |" : "");
    ctx_.invalidate();
  }

  bool isWaiting() const { return waiting_; }

  /// Animate the waiting hint.
  void tick(uint32_t nowMs) {
    if (!waiting_) return;
    if (nowMs - lastSpinMs_ < 180) return;
    lastSpinMs_ = nowMs;
    static const char spin[4] = {'|', '/', '-', '\\'};
    String text = "Waiting for SIP server ";
    text += spin[spinIndex_];
    spinIndex_ = (spinIndex_ + 1) & 3;
    waitingLabel_.setText(text.c_str());
    ctx_.invalidate();
  }

 private:
  static std::string trimCopy(const std::string& value) {
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin]))) {
      ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
      --end;
    }
    return value.substr(begin, end - begin);
  }

  void togglePasswordVisible() { setPasswordVisible(!passwordVisible_); }

  void setPasswordVisible(bool visible) {
    passwordVisible_ = visible;
    passwordField_.setPasswordMode(!visible);
    showPassword_.setLabel(visible ? "Hide" : "Show");
    ctx_.invalidate();
  }

  void save() {
    PhoneConfig cfg;
    cfg.user = trimCopy(userField_.text());
    cfg.password = trimCopy(passwordField_.text());
    cfg.server = serverField_.text();
    ctx_.applyConfig(cfg);
  }

  TelephoneContext<RGB_T>& ctx_;
  tinymd::Label<RGB_T> title_;
  tinymd::TextField<RGB_T> userField_;
  tinymd::TextField<RGB_T> passwordField_;
  tinymd::TextField<RGB_T> serverField_;
  tinymd::Button<RGB_T> showPassword_;
  bool passwordVisible_ = false;
  tinymd::Button<RGB_T> cancel_;
  tinymd::Button<RGB_T> save_;
  tinymd::Label<RGB_T> waitingLabel_;
  tinymd::Keyboard<RGB_T> keyboard_;
  bool waiting_ = false;
  uint32_t lastSpinMs_ = 0;
  uint8_t spinIndex_ = 0;
  int32_t waitY_ = 0;
};

}  // namespace tinysip
