#pragma once
// The Add and Edit dialog of the contacts: every field of the address. The name is typed only for a manual
// address that has no name from the server, the network or the settings. The number the server gave is
// shown as text (display only). Home, Work and Mobile are the phone numbers that can be typed. When a
// field is focused the form moves up, so that the field stays above the keyboard.

#include <stddef.h>
#include <stdint.h>
#include <algorithm>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <TinyMaterialDesign.h>

#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief Dialog that adds or edits a contact.
 *
 * The dialog that adds a contact or edits one: the name, the numbers with their
 * labels, and the actions to save or cancel.  ContactsPage opens it.
 */
template <typename RGB_T>
class ContactEditDialog {
 public:
  /// The panel: presented by showAdd() and showEdit()
  tinymd::Container<RGB_T> view;

  /// Called with the name of the address when its Delete button is tapped (manual addresses only)
  std::function<void(const std::string&)> onDelete;

  /// Creates the dialog on the telephone's context.
  explicit ContactEditDialog(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the panel over the pages area
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    const int32_t margin = kTelephoneMargin;
    // the title is shown on tall pages only (the room above the form)
    const bool contactFull = h >= 420;
    top_ = contactFull ? 26 : 0;
    const int32_t contactRow = keyboardRowHeight(h, 236 + top_);
    keyboardY_ = y + h - 5 * contactRow;
    baseY_ = y;
    formX_ = x + margin;
    formW_ = w - 2 * margin;
    buttonH_ = 28;
    view.bounds = pages;
    background_ = tinymd::Card<RGB_T>(pages);
    panelTitle_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 4, w - 2 * margin, 22), "Add contact",
                                       tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    panelTitle_.visible = contactFull;
    // the rows are placed by placeForm()
    const tinymd::Bounds none(0, 0, 1, 1);
    field_ = tinymd::TextField<RGB_T>(none, "Name", "sip user name");
    nameText_ = tinymd::Label<RGB_T>(none, "", tinymd::TypographyRole::kTitle, tinymd::TextAlign::kStart);
    serverCaption_ = tinymd::Label<RGB_T>(none, "Server number", tinymd::TypographyRole::kLabel, tinymd::TextAlign::kStart);
    sources_ = SourceIcons<RGB_T>();
    serverValue_ = tinymd::Label<RGB_T>(none, "", tinymd::TypographyRole::kBody, tinymd::TextAlign::kStart);
    for (tinymd::Label<RGB_T>* l : {&nameText_, &serverCaption_, &serverValue_}) {
      l->setOnBackground(true);
    }
    home_ = tinymd::TextField<RGB_T>(none, "Home", "phone number");
    work_ = tinymd::TextField<RGB_T>(none, "Work", "phone number");
    mobile_ = tinymd::TextField<RGB_T>(none, "Mobile", "phone number");
    cancel_ = tinymd::Button<RGB_T>(none, "Cancel", tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() { ctx_.screen->dismissDialog(); };
    delete_ = tinymd::Button<RGB_T>(none, "Delete", tinymd::ButtonVariant::kOutlined);
    delete_.onClick = [this]() {
      if (onDelete) onDelete(name_);
    };
    ok_ = tinymd::Button<RGB_T>(none, "OK", tinymd::ButtonVariant::kFilled);
    ok_.onClick = [this]() { submit(); };
    keyboard_ = tinymd::Keyboard<RGB_T>(tinymd::Bounds(x, keyboardY_, w, 5 * contactRow));
    keyboard_.manage(field_);
    scrollOnFocus(field_, 38);
    keyboard_.manage(home_);
    scrollOnFocus(home_, 118);
    keyboard_.manage(work_);
    scrollOnFocus(work_, 160);
    keyboard_.manage(mobile_);
    scrollOnFocus(mobile_, 202);
    view.addChild(background_);
    view.addChild(panelTitle_);
    view.addChild(field_);
    view.addChild(nameText_);
    view.addChild(serverCaption_);
    view.addChild(serverValue_);
    view.addChild(sources_);
    view.addChild(home_);
    view.addChild(work_);
    view.addChild(mobile_);
    view.addChild(cancel_);
    view.addChild(delete_);
    view.addChild(ok_);
    view.addChild(keyboard_);
    placeForm();
  }

  /// The Add dialog: the name is typed, the numbers are empty
  void showAdd() {
    PhoneContact empty;
    open(Mode::kAdd, "Add contact", empty);
  }

  /// The Edit dialog of an address of the list
  void showEdit(const PhoneContact& c) { open(Mode::kRename, "Edit contact", c); }

 private:
  enum class Mode { kAdd, kRename };  // the Add and the Edit dialog share the panel

  void open(Mode mode, const char* title, const PhoneContact& c) {
    if (ctx_.screen == nullptr) return;
    const bool typed = mode == Mode::kAdd || isNameTyped(c);
    mode_ = mode;
    name_ = c.name;
    deleteShown_ = mode == Mode::kRename && c.has(kSourceManual);
    scroll_ = 0;
    panelTitle_.setText(title);
    field_.setText(c.name.c_str());
    field_.setError("");
    field_.visible = typed;
    nameText_.setText(c.name.c_str());
    nameText_.visible = !typed;
    sources_.sources = c.sources;
    valueText_ = valueLine(c);
    serverValue_.setText(valueText_.c_str());
    setTelField(home_, c, "Home");
    setTelField(work_, c, "Work");
    setTelField(mobile_, c, "Mobile");
    placeForm();
    ctx_.screen->presentDialog(view);
    if (typed) field_.focus();
  }

  // The name is typed only for a manual address that has no name from the server, the network or the settings
  static bool isNameTyped(const PhoneContact& c) {
    return c.has(kSourceManual) && !c.has(kSourceServer) && !c.has(kSourceDiscovery) && !c.has(kSourceOwn);
  }

  // the server's number, or "not assigned"; the address found on the network follows it
  static std::string valueLine(const PhoneContact& c) {
    std::string text = c.serverNumber.empty() ? std::string("not assigned") : c.serverNumber;
    if (c.has(kSourceDiscovery)) {
      text += "   at " + std::string(c.address.toString().c_str()) + ":" + std::string(String(c.port).c_str());
    }
    return text;
  }

  // Places the rows of the panel, moved up by scroll_. Cancel, Delete (manual rows only) and OK share the
  // bottom row.
  void placeForm() {
    const int32_t top = baseY_ + top_ - scroll_;
    const int32_t x = formX_;
    const int32_t w = formW_;
    field_.bounds = tinymd::Bounds(x, top, w, 38);
    nameText_.bounds = tinymd::Bounds(x, top + 14, w, 24);
    serverCaption_.bounds = tinymd::Bounds(x, top + 40, w / 2, 14);
    sources_.bounds = tinymd::Bounds(x + w / 2, top + 38, w - w / 2, 16);
    serverValue_.bounds = tinymd::Bounds(x, top + 54, w, 22);
    home_.bounds = tinymd::Bounds(x, top + 80, w, 38);
    work_.bounds = tinymd::Bounds(x, top + 122, w, 38);
    mobile_.bounds = tinymd::Bounds(x, top + 164, w, 38);
    const int32_t by = top + 208;
    const int32_t gap = 6;
    delete_.visible = deleteShown_;
    if (deleteShown_) {
      const int32_t slotW = (w - 2 * gap) / 3;
      cancel_.bounds = tinymd::Bounds(x, by, slotW, buttonH_);
      delete_.bounds = tinymd::Bounds(x + slotW + gap, by, slotW, buttonH_);
      ok_.bounds = tinymd::Bounds(x + 2 * (slotW + gap), by, slotW, buttonH_);
    } else {
      const int32_t halfW = (w - gap) / 2;
      cancel_.bounds = tinymd::Bounds(x, by, halfW, buttonH_);
      ok_.bounds = tinymd::Bounds(x + halfW + gap, by, halfW, buttonH_);
    }
  }

  // A field's focus also moves the form: bottom is the bottom of the field in the form (before any scroll)
  void scrollOnFocus(tinymd::TextField<RGB_T>& field, int32_t bottom) {
    auto manageFocus = field.onFocus;  // set by the keyboard's manage()
    field.onFocus = [this, manageFocus, bottom]() {
      if (manageFocus) manageFocus();
      showFieldAbove(bottom);
    };
  }

  // The form moves up just enough for the field that ends at bottom to stay above the keyboard
  void showFieldAbove(int32_t bottom) {
    const int32_t keyboardTop = keyboardY_ - (baseY_ + top_);
    scroll_ = std::max<int32_t>(0, bottom + 4 - keyboardTop);
    placeForm();
  }

  // the stored numbers of the address whose labels the fields do not show
  std::vector<ContactNumber> hiddenNumbersOf(const std::string& name) const {
    std::vector<ContactNumber> out;
    for (const PhoneContact& c : ctx_.contacts.rows()) {
      if (c.name != name) continue;
      for (const ContactNumber& n : c.manual) {
        if (!isSameLabel(n.label, "Home") && !isSameLabel(n.label, "Work") && !isSameLabel(n.label, "Mobile")) {
          out.push_back(n);
        }
      }
    }
    return out;
  }

  // the number of the address with this label (the labels are not case sensitive), empty if none
  void setTelField(tinymd::TextField<RGB_T>& field, const PhoneContact& c, const char* label) {
    std::string text;
    for (const ContactNumber& n : c.manual) {
      if (isSameLabel(n.label, label)) text = n.number;
    }
    field.setText(text.c_str());
    field.setError("");
  }

  static bool isSameLabel(const std::string& a, const char* b) {
    if (a.size() != strlen(b)) return false;
    for (size_t i = 0; i < a.size(); i++) {
      if ((a[i] | 0x20) != (b[i] | 0x20)) return false;
    }
    return true;
  }

  /// OK: the name (when typed) and the numbers are kept, or the reason is shown in the field. A number is
  /// kept as typed; its dialed form has no spaces or brackets.
  void submit() {
    const bool typed = field_.visible;
    const std::string name = field_.text();
    const std::string editing = mode_ == Mode::kAdd ? std::string() : name_;
    if (typed) {
      if (const char* problem = contactProblem(name, editing, ctx_.state.config.user, ctx_.contacts)) {
        field_.setError(problem);
        return;
      }
    }
    tinymd::TextField<RGB_T>* fields[] = {&home_, &work_, &mobile_};
    const char* labels[] = {"Home", "Work", "Mobile"};
    std::vector<ContactNumber> numbers;
    bool valid = true;
    for (size_t i = 0; i < 3; i++) {
      const std::string text = fields[i]->text();
      fields[i]->setError("");
      if (text.empty()) continue;
      if (!SipClient::isValidUserName(String(dialForm(text).c_str()))) {
        fields[i]->setError("Not a valid number");
        valid = false;
        continue;
      }
      ContactNumber n;
      n.label = labels[i];
      n.number = text;
      numbers.push_back(n);
    }
    if (!valid) return;
    // the numbers with other labels (from an older file) are kept with the typed ones: nothing is dropped
    const std::vector<ContactNumber> hidden = hiddenNumbersOf(name_);
    if (numbers.size() + hidden.size() > kMaxContactNumbers) {
      mobile_.setError("Three numbers at most: clear one");
      return;
    }
    numbers.insert(numbers.end(), hidden.begin(), hidden.end());
    const std::string target = typed ? name : name_;
    if (mode_ == Mode::kAdd) {
      if (!ctx_.addContact(name)) return;
    } else if (typed) {
      ctx_.renameContact(name_, name);
    }
    ctx_.setContactNumbers(target, numbers);
    ctx_.screen->dismissDialog();
  }

  TelephoneContext<RGB_T>& ctx_;
  Mode mode_ = Mode::kAdd;
  std::string name_;         // the name of the address being edited ("" when adding)
  bool deleteShown_ = false;  // the Delete button is shown (a manual address)
  tinymd::Card<RGB_T> background_;
  tinymd::Label<RGB_T> panelTitle_;
  SourceIcons<RGB_T> sources_;  // the sources of the address
  tinymd::TextField<RGB_T> field_;      // the name, typed for a manual address
  tinymd::Label<RGB_T> nameText_;       // the name of a server, network or own address (not typed)
  tinymd::TextField<RGB_T> home_;
  tinymd::TextField<RGB_T> work_;
  tinymd::TextField<RGB_T> mobile_;
  tinymd::Label<RGB_T> serverCaption_;  // "Server number" (display only)
  tinymd::Label<RGB_T> serverValue_;    // the server's number, the address found on the network
  std::string valueText_;
  tinymd::Button<RGB_T> cancel_;
  tinymd::Button<RGB_T> delete_;        // deletes the manual part of the address
  tinymd::Button<RGB_T> ok_;
  tinymd::Keyboard<RGB_T> keyboard_;
  int32_t baseY_ = 0;      // the top of the page the panel is laid out in
  int32_t top_ = 0;        // the form starts below the title (tall pages only)
  int32_t formX_ = 0;
  int32_t formW_ = 0;
  int32_t scroll_ = 0;     // how far the form is moved up for the keyboard
  int32_t keyboardY_ = 0;  // the top of the keyboard of the panel
  int32_t buttonH_ = 0;
};

}  // namespace tinysip
