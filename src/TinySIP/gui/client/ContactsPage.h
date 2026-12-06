#pragma once
// The Contacts page: one button per address of the list, with a presence icon at the left. A tap dials the
// address (or lists its numbers when it has several). While the contacts are edited, each row also has an
// Edit icon at its right. The menu button (top right) opens the ContactMenu, and the dialogs of the
// contacts (Edit, Delete, numbers) are shown from here.

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

#include "TinySIP/gui/client/ContactEditDialog.h"
#include "TinySIP/gui/client/ContactMenu.h"
#include "TinySIP/gui/client/DeleteContactDialog.h"
#include "TinySIP/gui/client/NumberChooserDialog.h"
#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief The contacts page.
 *
 * The contacts page: the scrollable list of the contacts, one row per contact
 * with its presence icon, its source icons and an edit button.  Tapping a row
 * opens its menu; the dialogs to add, edit, delete and choose a number are
 * opened from here.
 */
template <typename RGB_T>
class ContactsPage {
 public:
  /// The page: TelephoneGUI adds it to the screen
  tinymd::Container<RGB_T> view;

  /// Creates the page on the telephone's context.
  explicit ContactsPage(TelephoneContext<RGB_T>& ctx)
      : ctx_(ctx), menu_(ctx), edit_(ctx), delete_(ctx), numbers_(ctx) {
    menu_.onAdd = [this]() { showAdd(); };
    menu_.onEdit = [this]() {
      ctx_.state.contactsEditing = !ctx_.state.contactsEditing;
      refresh();
    };
    menu_.onDiscover = [this]() { ctx_.discover(); };
    menu_.onSettings = [this]() {
      if (ctx_.showSettings) ctx_.showSettings();
    };
    edit_.onDelete = [this](const std::string& name) { delete_.show(name); };
  }

  /// Builds the page in pages, with its menu and dialogs
  void begin(const tinymd::Bounds& pages) {
    const int32_t x = pages.x;
    const int32_t y = pages.y;
    const int32_t w = pages.w;
    const int32_t margin = kTelephoneMargin;
    const int32_t rowY = y + 40;  // below the title (y + 4, 28 high)
    const int32_t rowStep = 32;
    rowW_ = w - 2 * margin;
    view.bounds = pages;
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x + margin, y + 4, w - 2 * margin, 28), "Contacts",
                                  tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    title_.setOnBackground(true);
    view.addChild(title_);
    menuButton_ = tinymd::IconButton<RGB_T>(tinymd::Bounds(x + w - 44, y + 2, 36, 36), tinymd::drawMenu<RGB_T>);
    menuButton_.onClick = [this]() { showMenu(); };
    menuButton_.visible = true;  // in every mode: Discover is always in the menu
    view.addChild(menuButton_);
    rows_.resize(kTelephoneMaxContacts);  // sized before any row is added (the container keeps pointers)
    for (size_t i = 0; i < kTelephoneMaxContacts; i++) {
      const int32_t rowTop = rowY + static_cast<int32_t>(i) * rowStep;
      tinymd::Button<RGB_T>& b = rows_[i].button;
      b = tinymd::Button<RGB_T>(tinymd::Bounds(x + margin, rowTop, rowW_, 28), "", tinymd::ButtonVariant::kTonal);
      b.onClick = [this, i]() { select(i); };
      view.addChild(b);
      PresenceIcon<RGB_T>& icon = rows_[i].icon;
      icon.bounds = tinymd::Bounds(x + margin + 12, rowTop + 6, 16, 16);
      icon.visible = false;
      view.addChild(icon);
      tinymd::IconButton<RGB_T>& edit = rows_[i].edit;
      edit = tinymd::IconButton<RGB_T>(tinymd::Bounds(x + w - margin - kContactIconW, rowTop, kContactIconW, 28),
                                       drawEditGlyph<RGB_T>);
      edit.onClick = [this, i]() { showEdit(i); };
      edit.visible = false;
      view.addChild(edit);
    }
    menu_.begin(pages);
    edit_.begin(pages);
    delete_.begin(pages);
    numbers_.begin(pages);
  }

  /// The labels of the rows: the name and the number, and the presence icon. While the contacts are
  /// edited, the name is narrower and the Edit icon sits at its right.
  void refresh() {
    if (rows_.size() < kTelephoneMaxContacts) return;  // begin() has not built the rows yet
    const bool editing = ctx_.state.contactsEditing;
    const auto list = ctx_.contacts.rows();
    for (size_t i = 0; i < kTelephoneMaxContacts; i++) {
      tinymd::Button<RGB_T>& b = rows_[i].button;
      PresenceIcon<RGB_T>& icon = rows_[i].icon;
      const bool hasRow = i < list.size();
      b.bounds.w = editing ? rowW_ - kContactIconsSpace : rowW_;
      rows_[i].edit.visible = editing && hasRow;  // every row: the numbers, or the name of a manual row
      if (list.empty()) {  // one row explains how to add contacts
        b.setLabel(ctx_.state.contactsEditable ? "No contacts yet" : "No users on the server");
        b.enabled = false;
        b.visible = i == 0;
        icon.visible = false;
      } else if (hasRow) {
        const PhoneContact& c = list[i];
        const std::string number = c.number();
        const std::string label = number.empty() ? c.name : c.name + "  " + number;
        b.setLabel(label.c_str());  // Button keeps its own copy of the text
        b.enabled = true;
        b.visible = true;
        icon.online = c.isOnline() || ctx_.client.isPresenceOpen(String(c.name.c_str()));
        icon.visible = true;
      } else {
        b.visible = false;  // unused row
        icon.visible = false;
      }
    }
    ctx_.invalidate();
  }

  /// The menu switches its layout when the contacts are editable or not (Add and Edit are always there)
  void layoutMenu() { menu_.layout(); }

  /// The menu of the page, as its button does
  void showMenu() {
    menu_.setEditing(ctx_.state.contactsEditing);  // Edit, or Done while the Edit icons are shown
    if (ctx_.screen) ctx_.screen->presentDialog(menu_.view);
  }

  /// The Add dialog
  void showAdd() { edit_.showAdd(); }

  /// The Edit dialog of a row of the list (as the Edit icon does)
  void showEdit(size_t row) {
    const auto list = ctx_.contacts.rows();
    if (row < list.size()) edit_.showEdit(list[row]);
  }

  /// The delete confirmation of a row of the list
  void showDelete(size_t row) {
    const auto list = ctx_.contacts.rows();
    if (row < list.size()) delete_.show(list[row].name);
  }

  /// The numbers of an address, to choose the one to call
  void showNumbers(const std::string& name) { numbers_.show(name, true); }

  /// A tap on a row (as the row's button does): dials the address, or lists its numbers when it has several
  void tap(size_t index) { select(index); }

 private:
  /// A row was tapped: one number is dialed at once, several open the list to choose from
  void select(size_t index) {
    const auto list = ctx_.contacts.rows();
    if (index >= list.size() || ctx_.state.contactsEditing) return;
    const PhoneContact& row = list[index];
    if (row.has(kSourceOwn)) {
      // this phone's own address is not called: only its alternative numbers (added by hand) are
      const std::vector<ContactNumber>& alternatives = row.manual;
      if (alternatives.size() > 1) {
        numbers_.show(row.name, true);
      } else if (alternatives.size() == 1) {
        ctx_.dial(alternatives[0].dial);
      }
      return;
    }
    if (row.numbers().size() > 1) {
      numbers_.show(row.name, true);
      return;
    }
    ctx_.dial(row.dialTarget());
  }

  /**
   * @brief Widgets of one row of the contacts page.
   *
   * The widgets of one row of the contacts page: the button, the presence icon,
   * the edit icon and the source icons.
   */
  struct Row {
    tinymd::Button<RGB_T> button;
    PresenceIcon<RGB_T> icon;
    tinymd::IconButton<RGB_T> edit;  // the Edit icon, shown while editing
  };

  TelephoneContext<RGB_T>& ctx_;
  tinymd::Label<RGB_T> title_;
  tinymd::IconButton<RGB_T> menuButton_;
  std::vector<Row> rows_;  // sized in begin()
  int32_t rowW_ = 0;
  ContactMenu<RGB_T> menu_;
  ContactEditDialog<RGB_T> edit_;
  DeleteContactDialog<RGB_T> delete_;
  NumberChooserDialog<RGB_T> numbers_;
};

}  // namespace tinysip
