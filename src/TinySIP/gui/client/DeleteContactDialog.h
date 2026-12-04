#pragma once
// The delete confirmation of a manual address: only its manual part goes (the server's and the
// network's sources stay in the list).

#include <stddef.h>
#include <stdint.h>
#include <string>

#include "TinySIP/gui/client/TelephoneContext.h"

namespace tinysip {

/**
 * @brief The confirmation dialog shown before a contact is deleted.
 *
 * Cancel keeps the contact.
 */
template <typename RGB_T>
class DeleteContactDialog {
 public:
  /// The confirmation (a dialog): presented by show()
  tinymd::Dialog<RGB_T> view;

  /// Creates the dialog on the telephone's context.
  explicit DeleteContactDialog(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the confirmation over the pages area
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    view = tinymd::Dialog<RGB_T>(tinymd::Bounds(x + 16, y + 80, w - 32, 170), "Delete contact?", "");
    cancel_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - 220, y + 198, 80, 36), "Cancel",
                                    tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() { ctx_.screen->dismissDialog(); };
    view.addAction(cancel_);
    ok_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + w - 132, y + 198, 100, 36), "Delete");
    ok_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      ctx_.deleteContact(name_);
    };
    view.addAction(ok_);
  }

  /// Asks to delete the manual part of the address name (nothing is shown for an address without one)
  void show(const std::string& name) {
    if (ctx_.screen == nullptr || !ctx_.contacts.has(name, kSourceManual)) return;
    name_ = name;
    message_ = "Remove " + name_ + " from the contacts?";
    view.setMessage(message_.c_str());  // the dialog keeps the pointer: message_ stays
    ctx_.screen->presentDialog(view);
  }

 private:
  TelephoneContext<RGB_T>& ctx_;
  tinymd::Button<RGB_T> cancel_;
  tinymd::Button<RGB_T> ok_;
  std::string name_;     // the address to delete
  std::string message_;  // the text of the confirmation
};

}  // namespace tinysip
