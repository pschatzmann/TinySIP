#pragma once
// The Add user dialog of the SIP server: the name, the password and the extension of a new account.
// Add checks the name (new, not empty) and the password (not empty), then adds the account with
// SipServer::addAccount(); an empty extension gets the lowest free number. Cancel changes nothing.
// The fields are above the keyboard, which is part of the dialog.

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>

#include <TinyMaterialDesign.h>

#include "tinysip/server/SipServer.h"

namespace tinysip {

/**
 * @brief The Add user dialog of the server screen.
 *
 * The Add user dialog of the server screen: the name, the password and the
 * extension of a new account.  The extension is optional; empty gives the next
 * free number.
 */
template <typename RGB_T>
class AddUserDialog {
 public:
  /// The panel: presented by open()
  tinymd::Container<RGB_T> view;

  /// Called after an account was added (the server screen refreshes its list)
  std::function<void()> onAdded;

  /// Called when the dialog closes, by Cancel or by Add (the server screen shows its tabs again)
  std::function<void()> onClose;

  /// Creates the dialog for the server's accounts.
  explicit AddUserDialog(SipServer& server) : server_(server) {}

  /// Builds the panel over the pages area. screen is the screen the dialog is presented on.
  void begin(tinymd::Screen<RGB_T>& screen, const tinymd::Bounds& pages) {
    screen_ = &screen;
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    const int32_t margin = 16;
    const int32_t fieldH = 36;
    const int32_t gap = 4;
    const int32_t keyboardH = 120;
    const int32_t innerW = w - 2 * margin;
    view.bounds = pages;
    background_ = tinymd::Card<RGB_T>(pages);
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 4, innerW, 22), "Add user",
                                  tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    const int32_t firstY = y + 32;
    name_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, firstY, innerW, fieldH), "Name", "sip user name");
    password_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, firstY + fieldH + gap, innerW, fieldH),
                                         "Password", "phone password");
    password_.setPasswordMode(true);
    extension_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x + margin, firstY + 2 * (fieldH + gap), innerW, fieldH),
                                          "Extension", "empty: the next free number");
    // a number field: the numeric keypad, and only digits (the validator also refuses . - + :)
    extension_.setInputType(tinymd::InputType::kNumber);
    extension_.setValidator([](const std::string& s) { return isDigitsOnly(s); }, "Digits only");
    const int32_t buttonsY = firstY + 3 * (fieldH + gap) + 4;
    cancel_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - margin - 180, buttonsY, 80, 32), "Cancel",
                                    tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() {
      keyboard_.hide();
      screen_->dismissDialog();
      if (onClose) onClose();
    };
    add_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - margin - 92, buttonsY, 92, 32), "Add",
                                 tinymd::ButtonVariant::kFilled);
    add_.onClick = [this]() { submit(); };

    keyboard_ = tinymd::Keyboard<RGB_T>(tinymd::Bounds(x, y + h - keyboardH, w, keyboardH));
    keyboard_.manage(name_);
    keyboard_.manage(password_);
    keyboard_.manage(extension_);

    view.addChild(background_);
    view.addChild(title_);
    view.addChild(name_);
    view.addChild(password_);
    view.addChild(extension_);
    view.addChild(cancel_);
    view.addChild(add_);
    view.addChild(keyboard_);
  }

  /// Presents the dialog with empty fields
  void open() {
    if (screen_ == nullptr) return;
    name_.setText("");
    password_.setText("");
    extension_.setText("");
    name_.setError("");
    password_.setError("");
    extension_.setError("");
    screen_->presentDialog(view);
    name_.focus();
  }

 private:
  // The name is new: a name that exists would get the password of the new account
  bool isNameTaken(const std::string& name) const {
    const size_t accounts = server_.userCount();
    for (size_t i = 0; i < accounts; i++) {
      if (server_.userNameAt(i).equalsIgnoreCase(String(name.c_str()))) return true;
    }
    return false;
  }

  // an empty extension (the next free number) or only digits
  static bool isDigitsOnly(const std::string& s) {
    for (char c : s) {
      if (c < '0' || c > '9') return false;
    }
    return true;
  }

  void submit() {
    const std::string name = name_.text();
    const std::string password = password_.text();
    const std::string extension = extension_.text();
    if (!isDigitsOnly(extension)) {
      extension_.setError("Digits only");
      return;
    }
    if (name.empty()) {
      name_.setError("Enter a name");
      return;
    }
    if (isNameTaken(name)) {
      name_.setError("This name exists");
      return;
    }
    if (password.empty()) {
      password_.setError("Enter a password");
      return;
    }
    if (!server_.addAccount(String(name.c_str()), String(password.c_str()), String(extension.c_str()))) {
      // the server logs the reason: the list is full, or the extension is taken or not a number
      extension_.setError("Not added: check the extension");
      return;
    }
    keyboard_.hide();
    screen_->dismissDialog();
    if (onClose) onClose();
    if (onAdded) onAdded();
  }

  SipServer& server_;
  tinymd::Screen<RGB_T>* screen_ = nullptr;
  tinymd::Card<RGB_T> background_;
  tinymd::Label<RGB_T> title_;
  tinymd::TextField<RGB_T> name_;
  tinymd::TextField<RGB_T> password_;
  tinymd::TextField<RGB_T> extension_;
  tinymd::Button<RGB_T> cancel_;
  tinymd::Button<RGB_T> add_;
  tinymd::Keyboard<RGB_T> keyboard_;
};

}  // namespace tinysip
