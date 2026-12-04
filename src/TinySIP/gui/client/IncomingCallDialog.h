#pragma once
// The incoming-call popup: Reject and Answer, shown on whatever page is open while the call rings.

#include <stddef.h>
#include <stdint.h>
#include <algorithm>
#include <string>

#include "TinySIP/gui/client/TelephoneContext.h"

namespace tinysip {

/**
 * @brief Dialog for an incoming call.
 *
 * The dialog shown for an incoming call, with the caller's name and number and
 * the answer and reject actions.
 */
template <typename RGB_T>
class IncomingCallDialog {
 public:
  /// The popup (a dialog): presented by update(), not added to the page
  tinymd::Dialog<RGB_T> view;

  /// Creates the dialog on the telephone's context.
  explicit IncomingCallDialog(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the popup over the pages area: the card fits the page (170 px at most), centred
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    const int32_t incomingH = std::min<int32_t>(170, h - 16);
    const int32_t incomingY = y + (h - incomingH) / 2;  // centred on the page
    view = tinymd::Dialog<RGB_T>(tinymd::Bounds(x + 16, incomingY, w - 32, incomingH), "Incoming call", "");
    // Reject and Answer: the same size, the two halves of the card's bottom row
    const int32_t actionW = (w - 32 - 3 * 8) / 2;
    const int32_t buttonsY = incomingY + incomingH - 44;  // 8 px above the card's bottom edge
    reject_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + 16 + 8, buttonsY, actionW, 36), "Reject",
                                    tinymd::ButtonVariant::kOutlined);
    reject_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      ctx_.client.reject();
    };
    view.addAction(reject_);
    answer_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + 16 + 8 + actionW + 8, buttonsY, actionW, 36), "Answer");
    answer_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      ctx_.client.answer();
    };
    view.addAction(answer_);
  }

  /// The call changed state: the popup opens for an incoming call (who is the caller) and closes when
  /// the call leaves that state. It is closed only while it is still the presented dialog.
  void update(SipCallState state, const std::string& who) {
    if (ctx_.screen == nullptr) return;
    if (state == SipCallState::Incoming) {
      message_ = "From " + who;
      view.setMessage(message_.c_str());  // the dialog keeps the pointer: message_ stays
      ctx_.screen->presentDialog(view);
    } else if (ctx_.screen->presentedDialog() == &view) {
      ctx_.screen->dismissDialog();
    }
  }

 private:
  TelephoneContext<RGB_T>& ctx_;
  tinymd::Button<RGB_T> answer_;
  tinymd::Button<RGB_T> reject_;
  std::string message_;
};

}  // namespace tinysip
