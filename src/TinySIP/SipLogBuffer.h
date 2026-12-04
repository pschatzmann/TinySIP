#pragma once
// SipLogBuffer: keeps the last lines of the SIP log for a GUI page. Set it as the output of
// SipLogger::logger; everything is also written to Serial. A line longer than maxChars is cut.

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include <string>
#include <vector>

namespace tinysip {

/**
 * @brief Keeps the last lines of the SIP log.
 *
 * A Print that keeps the last lines of the SIP log in a fixed ring buffer, so
 * the Log pages of the GUIs can show them.  The number of lines and the length
 * of a line are set at construction; longer text is cut.
 */
class SipLogBuffer : public Print {
 public:
  /// Keeps at most maxLines lines of at most maxChars characters each.
  SipLogBuffer(int maxLines, int maxChars) : maxLines_(maxLines), maxChars_(maxChars) {}

  /// Appends one character; a newline or a full line ends the line.
  size_t write(uint8_t c) override {
    Serial.write(c);
    if (c == '\n') {
      lines_.push_back(current_);
      if (static_cast<int>(lines_.size()) > maxLines_) lines_.erase(lines_.begin());
      current_.clear();
    } else if (c != '\r' && static_cast<int>(current_.size()) < maxChars_) {
      current_ += static_cast<char>(c);
    }
    return 1;
  }

  /// The last lines, the oldest first
  const std::vector<std::string>& lines() const { return lines_; }

  /// Drops all lines.
  void clear() {
    lines_.clear();
    current_.clear();
  }

 private:
  int maxLines_;
  int maxChars_;
  std::vector<std::string> lines_;
  std::string current_;
};

}  // namespace tinysip
