#pragma once
// The menu of a page: the menu icon at the right of the page's title row, and the menu it opens (as the
// menu of the Contacts page). Phone, Messages and Log have one; each has Settings.

#include <stddef.h>
#include <stdint.h>
#include <functional>

#include "TinySIP/gui/client/TelephoneContext.h"

namespace tinysip {

/**
 * @brief The menu icon in the title row of a page and its menu.
 *
 * add() the items, then begin(): the icon is added to the page. Each item closes the menu, then runs
 * its action.
 */
template <typename RGB_T>
class PageMenu {
 public:
  static constexpr size_t kMaxItems = 4;

  /// The menu icon: in the title row of the page, at the right
  tinymd::IconButton<RGB_T> button;
  /// The menu (a dialog)
  tinymd::Menu<RGB_T> view;

  explicit PageMenu(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Adds an item (before begin()); false when the menu is full
  bool add(const char* title, std::function<void()> action) {
    if (count_ >= kMaxItems) return false;
    titles_[count_] = title;
    actions_[count_] = action;
    count_++;
    return true;
  }

  /// Builds the icon and the menu for the page in pages, and adds the icon to page
  void begin(const tinymd::Bounds& pages, tinymd::Container<RGB_T>& page) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    button = tinymd::IconButton<RGB_T>(tinymd::Bounds(x + w - 44, y + 2, 36, 36), tinymd::drawMenu<RGB_T>);
    button.onClick = [this]() { show(); };
    page.addChild(button);
    view = tinymd::Menu<RGB_T>(tinymd::Bounds(x + w - 196, y + 44, 184, static_cast<int32_t>(count_) * kItemH));
    for (size_t i = 0; i < count_; i++) {
      items_[i] = tinymd::ListItem<RGB_T>(view.itemRect(static_cast<int32_t>(i), kItemH), titles_[i]);
      items_[i].onClick = [this, i]() {
        ctx_.screen->dismissDialog();
        if (actions_[i]) actions_[i]();
      };
      view.addItem(items_[i]);
    }
    view.onOutsideTap = [this]() { ctx_.screen->dismissDialog(); };
  }

  /// Opens the menu
  void show() {
    if (ctx_.screen) ctx_.screen->presentDialog(view);
  }

 private:
  static constexpr int32_t kItemH = 44;

  TelephoneContext<RGB_T>& ctx_;
  const char* titles_[kMaxItems] = {};
  std::function<void()> actions_[kMaxItems];
  tinymd::ListItem<RGB_T> items_[kMaxItems];
  size_t count_ = 0;
};

}  // namespace tinysip
