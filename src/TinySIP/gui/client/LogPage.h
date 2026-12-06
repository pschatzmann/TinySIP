#pragma once
// The log page: the last lines of the SIP log. It owns the buffer that SipLogger writes to.

#include <stddef.h>
#include <stdint.h>
#include <vector>

#include "TinySIP/SipLogBuffer.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/PageMenu.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief The log page of the phone.
 *
 * The log page: the last lines of the SIP log (SipLogBuffer), refreshed while
 * the page is shown.
 */
template <typename RGB_T>
class LogPage {
 public:
  /// The page: TelephoneGUI adds it to the screen
  tinymd::Container<RGB_T> view;

  /// Lines on the page, and the characters of each (the buffer keeps this many)
  static constexpr int32_t kLines = 12;
  static constexpr int32_t kMinChars = 48;

  /// Creates the page on the telephone's context.
  explicit LogPage(TelephoneContext<RGB_T>& ctx) : ctx_(ctx), buffer_(kLines, kMinChars) {}

  /// Builds the page in pages, and sends the SIP log to its buffer
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;

    // Keep at least kMinChars, but scale with page width so larger displays
    // (or larger desktop windows) don't cut log lines too early.
    const int32_t rowWidth = w - 2 * kTelephoneMargin;
    const int32_t fitChars = rowWidth > 0 ? (rowWidth / 4) : kMinChars;
    const int32_t maxChars = fitChars > kMinChars ? fitChars : kMinChars;
    buffer_ = SipLogBuffer(kLines, maxChars);

    view.bounds = pages;
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + kTelephoneMargin, y + 4, w - 2 * kTelephoneMargin, 28), "Log",
                                  tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    title_.setOnBackground(true);
    view.addChild(title_);
    menu_.add("Settings", [this]() {
      if (ctx_.showSettings) ctx_.showSettings();
    });
    menu_.begin(pages, view);
    rows_.resize(kLines);
    for (int32_t r = 0; r < kLines; r++) {
      rows_[r] = tinymd::Label<RGB_T>(tinymd::Bounds(x + kTelephoneMargin, y + 40 + r * 15, w - 2 * kTelephoneMargin, 14),
                                      "", tinymd::TypographyRole::kLabel, tinymd::TextAlign::kStart);
      rows_[r].setOnBackground(true);
      view.addChild(rows_[r]);
    }
    SipLogger::logger.setOutput(buffer_);
  }

  /// The lines of the SIP log on the page
  void refresh() {
    const auto& lines = buffer_.lines();
    for (int32_t r = 0; r < kLines; r++) {
      rows_[r].setText(r < static_cast<int32_t>(lines.size()) ? lines[r].c_str() : "");
    }
    ctx_.invalidate();
  }

  /// Call from update(): while the page is shown, its lines are read again every 500 ms
  void tick(uint32_t nowMs) {
    if (view.visible && nowMs - lastMs_ >= 500) {
      lastMs_ = nowMs;
      refresh();
    }
  }

 private:
  TelephoneContext<RGB_T>& ctx_;
  PageMenu<RGB_T> menu_{ctx_};  // the menu icon in the title row: Settings
  SipLogBuffer buffer_;  // captures SipLogger's output
  tinymd::Label<RGB_T> title_;
  std::vector<tinymd::Label<RGB_T>> rows_;  // sized in begin()
  uint32_t lastMs_ = 0;
};

}  // namespace tinysip
