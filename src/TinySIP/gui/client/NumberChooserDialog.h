#pragma once
// The list of the numbers of a contact: a tap on a number dials it (a contact with several numbers
// opens it as "Call <name>"; "Numbers of <name>" lists them without dialing).

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief Dialog that picks a number of a contact.
 *
 * The dialog that picks one of the numbers of a contact when a call needs one.
 * Each number is shown with its label.
 */
template <typename RGB_T>
class NumberChooserDialog {
 public:
  /// The list (a panel): presented by show()
  tinymd::Container<RGB_T> view;

  /// Creates the dialog on the telephone's context.
  explicit NumberChooserDialog(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the list over the pages area: one row per number (the rows are added once)
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    rows_.resize(kMaxContactNumbers + 2);  // the found number, the extension and the manual ones
    view.bounds = pages;
    background_ = tinymd::Card<RGB_T>(pages);
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + kTelephoneMargin, y + 6, w - 2 * kTelephoneMargin, 24),
                                  "Numbers", tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    view.addChild(background_);
    view.addChild(title_);
    for (size_t i = 0; i < rows_.size(); i++) {
      rows_[i] = tinymd::ListItem<RGB_T>(
          tinymd::Bounds(x + kTelephoneMargin, y + 34 + static_cast<int32_t>(i) * 30, w - 2 * kTelephoneMargin, 28),
          "");
      rows_[i].visible = false;
      view.addChild(rows_[i]);
    }
    done_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + kTelephoneMargin, y + h - 38, w - 2 * kTelephoneMargin, 32),
                                  "Cancel", tinymd::ButtonVariant::kOutlined);
    done_.onClick = [this]() { ctx_.screen->dismissDialog(); };
    view.addChild(done_);
  }

  /// Lists the numbers of the address name. choosing: a tap dials the number (Cancel closes the list),
  /// else the list only shows them (Close).
  void show(const std::string& name, bool choosing) {
    if (ctx_.screen == nullptr) return;
    name_ = name;
    choosing_ = choosing;
    done_.setLabel(choosing ? "Cancel" : "Close");
    refresh();
    ctx_.screen->presentDialog(view);
  }

 private:
  // the numbers of the address being shown, in dialing order (the own address lists only its alternatives)
  std::vector<ContactNumber> numbersShown() const {
    for (const PhoneContact& c : ctx_.contacts.rows()) {
      if (c.name != name_) continue;
      std::vector<ContactNumber> list = c.numbers();
      if (c.has(kSourceOwn)) {
        std::vector<ContactNumber> own;
        for (const ContactNumber& n : list) {
          if (n.source == kSourceManual) own.push_back(n);
        }
        list = own;
      }
      return list;
    }
    return std::vector<ContactNumber>();
  }

  void refresh() {
    if (rows_.size() < kMaxContactNumbers + 2) return;
    title_text_ = std::string(choosing_ ? "Call " : "Numbers of ") + name_;
    title_.setText(title_text_.c_str());
    const std::vector<ContactNumber> list = numbersShown();
    for (size_t i = 0; i < rows_.size(); i++) {
      tinymd::ListItem<RGB_T>& row = rows_[i];
      row.visible = i < list.size();
      if (!row.visible) continue;
      const ContactNumber n = list[i];
      row.setTitle(((n.label.empty() ? std::string("number") : n.label) + "  " + n.number).c_str());
      row.onClick = [this, n]() { tapped(n); };
    }
  }

  void tapped(const ContactNumber& n) {
    if (ctx_.screen != nullptr) ctx_.screen->dismissDialog();
    ctx_.dial(n.dial);
  }

  TelephoneContext<RGB_T>& ctx_;
  tinymd::Card<RGB_T> background_;
  tinymd::Label<RGB_T> title_;
  std::string title_text_;
  std::vector<tinymd::ListItem<RGB_T>> rows_;  // sized in begin()
  tinymd::Button<RGB_T> done_;
  bool choosing_ = false;  // the list picks the number to call (a contact with several)
  std::string name_;       // the address whose numbers are shown
};

}  // namespace tinysip
