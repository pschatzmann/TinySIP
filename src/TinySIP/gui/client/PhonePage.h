#pragma once
// The phone page: the status line, the dial display, the keypad and the actions
// (DEL, Call or Answer or Transfer, End or Reject).
//
//   +-----------------------------+
//   | Registered as alice         |  status line (registration, call state, timer)
//   |              bob            |  number being dialed
//   |  [1]  [2]  [3]              |  keypad
//   |  [4]  [5]  [6]              |
//   |  [7]  [8]  [9]              |
//   |  [*]  [0]  [#]              |
//   |  [DEL] [Call] [End]         |  actions (Call becomes Answer, End Reject while ringing)
//   +-----------------------------+

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>

#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/PageMenu.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief The phone page: dial pad and call buttons.
 *
 * The phone page: the dial pad, the number being dialled, and the call and
 * hang-up buttons, with the state of the call shown above them.
 */
template <typename RGB_T>
class PhonePage {
 public:
  /// The page: TelephoneGUI adds it to the screen
  tinymd::Container<RGB_T> view;

  /// Creates the page on the telephone's context.
  explicit PhonePage(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the page in pages (below the status bar, above the tabs)
  void begin(const tinymd::Bounds& pages) {
    digits_.resize(12);  // the keys are added once: the containers keep pointers to them
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t h = pages.h;
    const int32_t margin = kTelephoneMargin;
    view.bounds = pages;
    const int32_t statusH = h * 14 / 100;
    const int32_t displayH = h * 14 / 100;
    const int32_t actionRows = 5;  // keypad rows 1..4 and the action row
    const int32_t rowH = (h - statusH - displayH) / actionRows;
    const int32_t colW = (w - margin * 4) / 3;

    // the status line leaves room for the menu icon at its right (and stays centered)
    status_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + 44, y + 4, w - 88, statusH - 8),
                                   "Not registered", tinymd::TypographyRole::kLabel, tinymd::TextAlign::kCenter);
    status_.setOnBackground(true);
    // the big font for a number; a longer text (a full address) gets a smaller font that fits
    display_ = FitLabel<RGB_T>(tinymd::Bounds(x + margin, y + statusH, w - 2 * margin, displayH), "",
                               tinymd::TypographyRole::kHeadline, tinymd::TextAlign::kCenter);
    display_.setOnBackground(true);
    view.addChild(status_);
    view.addChild(display_);
    menu_.add("Settings", [this]() {
      if (ctx_.showSettings) ctx_.showSettings();
    });
    menu_.begin(pages, view);

    static const char* const keys[4][3] = {{"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}, {"*", "0", "#"}};
    for (int32_t r = 0; r < 4; r++) {
      for (int32_t c = 0; c < 3; c++) {
        tinymd::Button<RGB_T>& b = digits_[r * 3 + c];
        const int32_t bx = x + margin + c * (colW + margin);
        const int32_t by = y + statusH + displayH + r * rowH + margin / 2;
        b = tinymd::Button<RGB_T>(tinymd::Bounds(bx, by, colW, rowH - margin), keys[r][c],
                                  tinymd::ButtonVariant::kTonal);
        const char* key = keys[r][c];
        b.onClick = [this, key]() { press(key); };
        view.addChild(b);
      }
    }

    const int32_t actionY = y + statusH + displayH + 4 * rowH + margin / 2;
    const int32_t actionH = rowH - margin;
    del_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin, actionY, colW, actionH), "DEL",
                                 tinymd::ButtonVariant::kText);
    del_.onClick = [this]() { backspace(); };
    call_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin + colW + margin, actionY, colW, actionH), "Call",
                                  tinymd::ButtonVariant::kFilled);
    call_.onClick = [this]() { onCallPressed(); };
    end_ = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin + 2 * (colW + margin), actionY, colW, actionH), "End",
                                 tinymd::ButtonVariant::kOutlined);
    end_.onClick = [this]() { ctx_.client.hangup(); };
    view.addChild(del_);
    view.addChild(call_);
    view.addChild(end_);
  }

  /// Text of the status line, labels of the action buttons and the display
  void refresh() {
    const TelephoneState& s = ctx_.state;
    char text[64];
    switch (s.callState) {
      case SipCallState::Idle:
        if (s.directMode && !s.nameUsedBy.empty()) {
          snprintf(text, sizeof(text), "Name used by %s", s.nameUsedBy.c_str());
        } else if (s.directMode) {
          snprintf(text, sizeof(text), "No server: direct calls");
        } else if (s.registered) {
          snprintf(text, sizeof(text), "Registered");
        } else if (s.registrationCode) {
          snprintf(text, sizeof(text), "Registration failed (%d)", s.registrationCode);
        } else {
          snprintf(text, sizeof(text), "Not registered");
        }
        break;
      case SipCallState::Calling:
        snprintf(text, sizeof(text), "Calling %s", peerNameOf(s.peer).c_str());
        break;
      case SipCallState::Ringing:
        snprintf(text, sizeof(text), "Ringing %s", peerNameOf(s.peer).c_str());
        break;
      case SipCallState::Incoming:
        snprintf(text, sizeof(text), "Incoming call from %s", peerNameOf(s.peer).c_str());
        break;
      case SipCallState::Connected: {
        uint32_t seconds = (millis() - s.connectedAtMs) / 1000;
        snprintf(text, sizeof(text), "In call %s %02u:%02u", peerNameOf(s.peer).c_str(),
                 (unsigned)(seconds / 60), (unsigned)(seconds % 60));
        break;
      }
    }
    status_.setText(text);
    // a contact's target ("bob@10.0.0.2:5060") shows as its name; typed digits as they are
    display_.setText(peerNameOf(String(s.number.c_str())).c_str());

    const bool idle = s.callState == SipCallState::Idle;
    const bool incoming = s.callState == SipCallState::Incoming;
    const bool connected = s.callState == SipCallState::Connected;
    const bool typing = idle || connected;  // a connected call takes a transfer number
    call_.setLabel(incoming ? "Answer" : (connected ? "Transfer" : "Call"));
    call_.enabled = incoming || (idle && !s.number.empty()) || (connected && !s.number.empty());
    end_.setLabel(incoming ? "Reject" : "End");
    end_.enabled = !idle;
    del_.enabled = typing && !s.number.empty();
    for (auto& b : digits_) b.enabled = typing;
    ctx_.invalidate();
  }

 private:
  void press(const char* key) {
    // while calling or ringing there is no typing; in a call the digits are the transfer number
    const SipCallState st = ctx_.state.callState;
    if (st != SipCallState::Idle && st != SipCallState::Connected) return;
    if (ctx_.state.number.size() < 24) ctx_.state.number += key;
    refresh();
  }

  void backspace() {
    if (ctx_.state.callState != SipCallState::Idle || ctx_.state.number.empty()) return;
    // a contact's target shows as its name only: DEL removes it whole, not a hidden character
    if (ctx_.state.number.find('@') != std::string::npos) {
      ctx_.state.number.clear();
    } else {
      ctx_.state.number.pop_back();
    }
    refresh();
  }

  void onCallPressed() {
    TelephoneState& s = ctx_.state;
    if (s.callState == SipCallState::Incoming) {
      ctx_.client.answer();
    } else if (s.callState == SipCallState::Idle && !s.number.empty()) {
      ctx_.client.call(s.number.c_str());
    } else if (s.callState == SipCallState::Connected && !s.number.empty()) {
      // the call goes to the number typed during the call; the number is cleared once it is sent
      if (ctx_.client.transfer(s.number.c_str())) {
        s.number.clear();
        refresh();
      }
    }
  }

  TelephoneContext<RGB_T>& ctx_;
  PageMenu<RGB_T> menu_{ctx_};  // the menu icon in the status line: Settings
  tinymd::Label<RGB_T> status_;
  FitLabel<RGB_T> display_;
  std::vector<tinymd::Button<RGB_T>> digits_;  // sized in begin()
  tinymd::Button<RGB_T> del_;
  tinymd::Button<RGB_T> call_;
  tinymd::Button<RGB_T> end_;
};

}  // namespace tinysip
