#pragma once
// The Add user dialog of the SIP server: the name, the password and the extension of a new account.
// Add checks the name (new, not empty) and the password (not empty), then adds the account with
// SipServer::addAccount(); an empty extension gets the lowest free number. Cancel changes nothing.
// Edit cannot show the password (the server keeps only its digest): the field starts empty, and an
// empty field keeps the password.
// The fields are above the keyboard, which is part of the dialog.

#include <stddef.h>
#include <stdint.h>
#include <cctype>
#include <functional>
#include <string>

#include <TinyMaterialDesign.h>

#include "TinySIP/server/SipServer.h"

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

  /// Called after an account was edited.
  std::function<void()> onEdited;

  /// Called after an account was deleted.
  std::function<void()> onDeleted;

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
    // Button geometry must fit small displays (e.g. 240 px wide) as well as
    // desktop windows. Compute from available width instead of fixed x values.
    const int32_t buttonGap = 8;
    const int32_t buttonH = 32;
    const int32_t rowX = x + margin;
    const int32_t rowW = innerW;
    const int32_t twoW = (rowW - buttonGap) / 2;
    const int32_t threeW = (rowW - 2 * buttonGap) / 3;
    cancelAddBounds_ = tinymd::Bounds(rowX, buttonsY, twoW, buttonH);
    addAddBounds_ = tinymd::Bounds(rowX + twoW + buttonGap, buttonsY, rowW - twoW - buttonGap, buttonH);
    cancelEditBounds_ = tinymd::Bounds(rowX, buttonsY, threeW, buttonH);
    deleteEditBounds_ = tinymd::Bounds(rowX + threeW + buttonGap, buttonsY, threeW, buttonH);
    addEditBounds_ =
      tinymd::Bounds(rowX + 2 * (threeW + buttonGap), buttonsY, rowW - 2 * (threeW + buttonGap), buttonH);

    cancel_ = tinymd::Button<RGB_T>(cancelAddBounds_, "Cancel",
                                    tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() {
      keyboard_.hide();
      screen_->dismissDialog();
      if (onClose) onClose();
    };
    delete_ = tinymd::Button<RGB_T>(deleteEditBounds_, "Delete",
                    tinymd::ButtonVariant::kOutlined);
    delete_.onClick = [this]() { removeCurrent(); };

    add_ = tinymd::Button<RGB_T>(addAddBounds_, "Add",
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
    view.addChild(delete_);
    view.addChild(add_);
    view.addChild(keyboard_);
    delete_.visible = false;
  }

  /// Presents the dialog with empty fields
  void open() {
    if (screen_ == nullptr) return;
    editMode_ = false;
    editingName_ = String();
    name_.setText("");
    password_.setText("");
    extension_.setText("");
    name_.setError("");
    password_.setError("");
    extension_.setError("");
    title_.setText("Add user");
    add_.setLabel("Add");
    cancel_.bounds = cancelAddBounds_;
    add_.bounds = addAddBounds_;
    delete_.visible = false;
    name_.enabled = true;
    screen_->presentDialog(view);
    name_.focus();
  }

  /// Presents the same dialog to edit or delete an existing account.
  void openEdit(const String& user, const String& extension) {
    if (screen_ == nullptr) return;
    editMode_ = true;
    editingName_ = user;
    name_.setText(user.c_str());
    password_.setText("");  // the server has only the digest: empty keeps the password
    extension_.setText(extension.c_str());
    name_.setError("");
    password_.setError("");
    extension_.setError("");
    title_.setText("Edit user");
    add_.setLabel("Save");
    cancel_.bounds = cancelEditBounds_;
    delete_.bounds = deleteEditBounds_;
    add_.bounds = addEditBounds_;
    delete_.visible = true;
    name_.enabled = false;
    screen_->presentDialog(view);
    password_.focus();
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
    const std::string name = editMode_ ? std::string(editingName_.c_str()) : trimCopy(name_.text());
    const std::string password = trimCopy(password_.text());
    const std::string extension = trimCopy(extension_.text());
    if (!isDigitsOnly(extension)) {
      extension_.setError("Digits only");
      return;
    }
    if (name.empty()) {
      name_.setError("Enter a name");
      return;
    }
    if (!editMode_ && isNameTaken(name)) {
      name_.setError("This name exists");
      return;
    }
    if (password.empty() && !editMode_) {
      password_.setError("Enter a password");
      return;
    }
    // edit with an empty password: the password stays, only the extension may change
    const bool ok = editMode_
                        ? server_.editAccount(String(name.c_str()), String(password.c_str()), String(extension.c_str()))
                        : server_.addAccount(String(name.c_str()), String(password.c_str()), String(extension.c_str()));
    if (!ok) {
      // the server logs the reason: the list is full, or the extension is taken or not a number
      extension_.setError("Not added: check the extension");
      return;
    }
    keyboard_.hide();
    screen_->dismissDialog();
    if (onClose) onClose();
    if (editMode_) {
      if (onEdited) onEdited();
    } else {
      if (onAdded) onAdded();
    }
  }

  void removeCurrent() {
    if (!editMode_ || editingName_.length() == 0) return;
    if (!server_.removeAccount(editingName_)) {
      extension_.setError("Not deleted");
      return;
    }
    keyboard_.hide();
    screen_->dismissDialog();
    if (onClose) onClose();
    if (onDeleted) onDeleted();
  }

  SipServer& server_;
  tinymd::Screen<RGB_T>* screen_ = nullptr;
  tinymd::Card<RGB_T> background_;
  tinymd::Label<RGB_T> title_;
  tinymd::TextField<RGB_T> name_;
  tinymd::TextField<RGB_T> password_;
  tinymd::TextField<RGB_T> extension_;
  tinymd::Button<RGB_T> cancel_;
  tinymd::Button<RGB_T> delete_;
  tinymd::Button<RGB_T> add_;
  tinymd::Keyboard<RGB_T> keyboard_;
  tinymd::Bounds cancelAddBounds_;
  tinymd::Bounds addAddBounds_;
  tinymd::Bounds cancelEditBounds_;
  tinymd::Bounds deleteEditBounds_;
  tinymd::Bounds addEditBounds_;
  bool editMode_ = false;
  String editingName_;
};

}  // namespace tinysip
