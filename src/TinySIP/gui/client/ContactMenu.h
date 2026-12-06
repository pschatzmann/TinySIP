#pragma once
// The menu of the Contacts page: Add, Edit / Done (switches the Edit and Delete icons on and off), Discover
// and Settings (the settings page is not a tab).
// It is presented over the page by ContactsPage.

#include <stddef.h>
#include <stdint.h>
#include <functional>

#include "TinySIP/gui/client/TelephoneContext.h"

namespace tinysip {

/**
 * @brief Menu of a contact row.
 *
 * The menu of a contact row, shown as a dialog with the actions of the contact:
 * Add, Edit, Discover and Settings.  Each action closes the menu and then calls its
 * callback.
 */
template <typename RGB_T>
class ContactMenu {
 public:
  /// The menu (a dialog): presented by ContactsPage
  tinymd::Menu<RGB_T> view;

  /// The items: each one closes the menu, then runs its action
  std::function<void()> onAdd;
  std::function<void()> onEdit;
  std::function<void()> onDiscover;
  std::function<void()> onSettings;

  /// Creates the menu on the telephone's context.
  explicit ContactMenu(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Builds the menu at the top right of the pages area
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    view = tinymd::Menu<RGB_T>(tinymd::Bounds(x + w - 196, y + 44, 184, kItems * kItemH));
    add_ = tinymd::ListItem<RGB_T>(view.itemRect(0, kItemH), "Add");
    add_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      if (onAdd) onAdd();
    };
    view.addItem(add_);
    edit_ = tinymd::ListItem<RGB_T>(view.itemRect(1, kItemH), "Edit");
    edit_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      if (onEdit) onEdit();
    };
    view.addItem(edit_);
    discover_ = tinymd::ListItem<RGB_T>(view.itemRect(2, kItemH), "Discover");
    discover_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      if (onDiscover) onDiscover();
    };
    view.addItem(discover_);
    settings_ = tinymd::ListItem<RGB_T>(view.itemRect(3, kItemH), "Settings");
    settings_.onClick = [this]() {
      ctx_.screen->dismissDialog();
      if (onSettings) onSettings();
    };
    view.addItem(settings_);
    layout();
    view.onOutsideTap = [this]() { ctx_.screen->dismissDialog(); };
  }

  /// The second item is Edit, or Done while the contacts are edited (it ends the edit mode)
  void setEditing(bool editing) { edit_.setTitle(editing ? "Done" : "Edit"); }

  /// The menu always has Add, Edit, Discover and Settings (in every mode)
  void layout() {
    add_.visible = true;
    edit_.visible = true;
    edit_.bounds = view.itemRect(1, kItemH);
    discover_.bounds = view.itemRect(2, kItemH);
    settings_.bounds = view.itemRect(3, kItemH);
    view.bounds.h = kItems * kItemH;
  }

 private:
  static constexpr int32_t kItemH = 44;
  static constexpr int32_t kItems = 4;

  TelephoneContext<RGB_T>& ctx_;
  tinymd::ListItem<RGB_T> add_;
  tinymd::ListItem<RGB_T> edit_;
  tinymd::ListItem<RGB_T> discover_;
  tinymd::ListItem<RGB_T> settings_;
};

}  // namespace tinysip
