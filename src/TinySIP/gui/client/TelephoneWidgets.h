#pragma once
// The parts of the telephone screen that more than one page or dialog uses: the sizes, the edit glyph,
// the presence icon of a contact, the source icons of an address and the height of a keyboard row.

#include <stddef.h>
#include <stdint.h>
#include <TinyMaterialDesign.h>

#include "TinySIP/client/Telephone.h"  // kTelephoneMaxContacts

#include <algorithm>

#include "TinySIP/client/SipContacts.h"

namespace tinysip {

/// The side margin of the pages (px)
constexpr int32_t kTelephoneMargin = 8;

// Width of the Edit icon button of a contact row, and the room it takes with its gap
constexpr int32_t kContactIconW = 30;
constexpr int32_t kContactIconsSpace = kContactIconW + 6;


// Edit (pencil) glyph, drawn inside the bounds of its icon button
template <typename RGB_T>
void drawEditGlyph(tinygpu::ISurface<RGB_T>& target, const tinymd::Bounds& r, RGB_T color,
                   uint8_t thickness = 2) {
  const tinymd::Bounds in = r.inset(static_cast<int32_t>(r.w * 0.2f));
  tinymd::drawLineThick(target, in.x, in.bottom(), in.right(), in.y, color, thickness);  // the pencil
  tinymd::drawLineThick(target, in.x, in.bottom(), in.x + in.w / 4, in.bottom() - in.h / 4, color,
                        thickness);  // its tip
}

// Contacts glyph (a head above the shoulders), drawn inside the bounds of its icon button
template <typename RGB_T>
void drawContactsGlyph(tinygpu::ISurface<RGB_T>& target, const tinymd::Bounds& r, RGB_T color,
                       uint8_t thickness = 2) {
  (void)thickness;
  const tinymd::Bounds in = r.inset(-2);  // IconButton gives the middle half of the button: a bit more
  const int32_t head = std::max<int32_t>(3, in.h * 3 / 11);  // the radius of the head
  const int32_t bodyY = in.y + 2 * head + 2;
  const int32_t bodyW = std::max<int32_t>(4 * head, in.w * 3 / 4);
  target.fillCircle(tinymd::toPx(in.centerX()), tinymd::toPx(in.y + head), static_cast<int>(head), color);
  target.fillRoundRect(tinymd::toPx(in.centerX() - bodyW / 2), tinymd::toPx(bodyY), tinymd::toPx(bodyW),
                       tinymd::toPx(in.bottom() - bodyY), static_cast<size_t>(head), color);
}

// A keyboard sits at the bottom of a page pageH px high. Its five rows are 20 to 36 px tall, as the
// room above the form (formH px) allows.
inline int32_t keyboardRowHeight(int32_t pageH, int32_t formH) {
  return std::min<int32_t>(36, std::max<int32_t>(20, (pageH - formH) / 5));
}

/**
 * @brief A label whose text is shrunk to fit.
 *
 * A label that draws its text with the largest font that fits its width: the headline font for a
 * short number, then the title, body and label fonts for a longer one (e.g. a full address). Text
 * that is too wide even for the label font is drawn with it anyway.
 */
template <typename RGB_T>
class FitLabel : public tinymd::Label<RGB_T> {
 public:
  using tinymd::Label<RGB_T>::Label;

  /// Picks the font for the text, then draws the label.
  void draw(tinygpu::ISurface<RGB_T>& target) override {
    static const tinymd::TypographyRole roles[] = {tinymd::TypographyRole::kHeadline, tinymd::TypographyRole::kTitle,
                                                   tinymd::TypographyRole::kBody, tinymd::TypographyRole::kLabel};
    const size_t width = this->bounds.w > 0 ? static_cast<size_t>(this->bounds.w) : 0;
    for (const tinymd::TypographyRole role : roles) {
      this->setRole(role);
      tinygpu::IFont<RGB_T>* font = tinymd::fontForTypographyRole(role, this->theme());
      if (font != nullptr && font->measureTextWidth(this->text().c_str()) <= width) break;
    }
    tinymd::Label<RGB_T>::draw(target);
  }
};

/**
 * @brief Presence icon of a contact.
 *
 * The presence icon of a contact: a filled dot in the primary colour when the
 * contact is online, and a ring in the outline colour when it is offline.
 */
template <typename RGB_T>
class PresenceIcon : public tinymd::Widget<RGB_T> {
 public:
  bool online = false;

  /// Draws the presence circle of the contact.
  void draw(tinygpu::ISurface<RGB_T>& target) override {
    const int32_t size = this->bounds.w < this->bounds.h ? this->bounds.w : this->bounds.h;
    const int32_t r = size / 2 - 1;
    const size_t cx = tinymd::toPx(this->bounds.centerX());
    const size_t cy = tinymd::toPx(this->bounds.centerY());
    if (online) {
      target.fillCircle(cx, cy, tinymd::toPx(r), this->theme().colors.primary);
    } else {
      target.drawCircle(cx, cy, tinymd::toPx(r), this->theme().colors.outline);
      target.drawCircle(cx, cy, tinymd::toPx(r - 1), this->theme().colors.outline);
    }
  }
};

/**
 * @brief Icons of the sources of a contact.
 *
 * The sources of a contact as icons, in a row with no text: a server rack
 * (Server), the Wi-Fi waves (Discovery), a pencil (Manual) and a person (Own).
 * Only the sources the contact has are drawn.
 */
template <typename RGB_T>
class SourceIcons : public tinymd::Widget<RGB_T> {
 public:
  uint8_t sources = 0;  // the bits of PhoneContact::sources

  /// Draws the source icons of the contact.
  void draw(tinygpu::ISurface<RGB_T>& target) override {
    const RGB_T color = this->theme().colors.onSurface;
    int32_t x = this->bounds.x;
    const int32_t y = this->bounds.y;
    if (sources & kSourceServer) {
      drawServer(target, x, y, color);
      x += kIcon + kGap;
    }
    if (sources & kSourceDiscovery) {
      tinymd::drawWifi(target, tinymd::Bounds(x, y, kIcon, kIcon), color);
      x += kIcon + kGap;
    }
    if (sources & kSourceManual) {
      drawEditGlyph<RGB_T>(target, tinymd::Bounds(x, y, kIcon, kIcon), color);
      x += kIcon + kGap;
    }
    if (sources & kSourceOwn) {
      drawPerson(target, x, y, color);
    }
  }

 private:
  static constexpr int32_t kIcon = 16;
  static constexpr int32_t kGap = 8;

  // two stacked boxes, each with a light
  static void drawServer(tinygpu::ISurface<RGB_T>& target, int32_t x, int32_t y, RGB_T color) {
    target.drawRoundRect(tinymd::toPx(x), tinymd::toPx(y + 1), tinymd::toPx(kIcon), tinymd::toPx(6), 2, color);
    target.drawRoundRect(tinymd::toPx(x), tinymd::toPx(y + 9), tinymd::toPx(kIcon), tinymd::toPx(6), 2, color);
    target.fillCircle(tinymd::toPx(x + 12), tinymd::toPx(y + 4), 1, color);
    target.fillCircle(tinymd::toPx(x + 12), tinymd::toPx(y + 12), 1, color);
  }

  // a head above the shoulders
  static void drawPerson(tinygpu::ISurface<RGB_T>& target, int32_t x, int32_t y, RGB_T color) {
    target.fillCircle(tinymd::toPx(x + 8), tinymd::toPx(y + 4), 4, color);
    target.fillRoundRect(tinymd::toPx(x + 2), tinymd::toPx(y + 10), tinymd::toPx(12), tinymd::toPx(6), 3, color);
  }
};


}  // namespace tinysip
