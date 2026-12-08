#pragma once
// The messages page: text messages (SIP MESSAGE, see docs/text-messages.md), as conversations.
//
//   List          one row per conversation: the name, the last message ("You: ..." for one that
//                 was sent), how long ago, and a badge with the number of unread messages. The newest
//                 conversation is on top. The menu in the title row has New message (starts a
//                 conversation) and Settings.
//   Conversation  Back, the name, and the messages as bubbles (tinymd::BubbleView): the ones that
//                 came in on the left, the ones sent on the right, the newest at the bottom; drag to
//                 see the older ones. Under the last message sent its state: Sending, Delivered,
//                 Stored (the server keeps it for a user that is offline), Failed (404) or Not sent.
//                 The text (several lines: Enter adds a line, Done closes the keyboard) and Send
//                 are at the bottom, above the keyboard while typing.
//   New message   the To field and, next to it, the contacts icon (it lists the contacts: a tap puts
//                 the name into To); the text right below, as high as the room allows; Cancel (back
//                 to the list) and Send under it.
//
// A conversation is the other side's name: "bob" from the server and "bob@192.168.1.23:5062" without
// one are the same conversation, and the answer goes to the address it last came from.
//
// The messages are kept by a SipMessageHistory: in a JSON file when the telephone has storage
// (TelephoneGUI sets it), else in RAM. The last kMaxMessages of the last kMaxConversations conversations
// are kept. In RAM are only the rows of the list (with a short preview of the last message) and the
// messages of the open conversation.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "TinySIP/client/SipMessageHistory.h"
#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/PageMenu.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"

namespace tinysip {

/**
 * @brief The messages page of the phone: the conversations and one conversation.
 */
template <typename RGB_T>
class MessagesPage {
 public:
  /// The page: TelephoneGUI adds it to the screen
  tinymd::Container<RGB_T> view;

  static constexpr size_t kMaxConversations = Telephone::kMaxConversations;
  static constexpr size_t kMaxMessages = Telephone::kMaxMessages;  // per conversation

  /// One message of a conversation
  using Message = SipChatMessage;

  /// A row of the list: one conversation (its messages are in the history)
  struct Conversation {
    std::string name;     // as shown (the user part of the address)
    std::string address;  // where an answer goes (what sendMessage() takes)
    std::string preview;  // the start of the last message
    bool lastOutgoing = false;
    size_t unread = 0;    // the messages marked unread in the history (also the ones of the last run)
    uint32_t lastMs = 0;  // millis() of the last message (timeKnown: since the phone started)
    bool timeKnown = false;
    uint32_t lastTime = 0;  // the time of the last message: seconds since 1970 (0: unknown)
    uint32_t order = 0;   // the id of the last message: the list is sorted by it (0: no message yet)
  };

  /// Creates the page on the telephone's context.
  explicit MessagesPage(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

  /// Where the messages are kept (default: in RAM). The list is read from it again. The history must
  /// live as long as the page.
  void setHistory(SipMessageHistory& history) {
    history_ = &history;
    reload();
  }

  /// Builds the page in pages
  void begin(const tinymd::Bounds& pages) {
    x_ = pages.x;
    y_ = pages.y;
    w_ = pages.w;
    h_ = pages.h;
    const int32_t m = kTelephoneMargin;
    view.bounds = pages;

    // ---- the list of conversations
    title_ = tinymd::Label<RGB_T>(tinymd::Bounds(x_ + m, y_ + 4, w_ - 2 * m, 28), "Messages",
                                  tinymd::TypographyRole::kTitle, tinymd::TextAlign::kCenter);
    title_.setOnBackground(true);
    list_.bounds = tinymd::Bounds(x_, y_ + kHeaderH, w_, h_ - kHeaderH);
    for (size_t i = 0; i < kMaxConversations; i++) {
      rows_[i] = tinymd::ListItem<RGB_T>(
          tinymd::Bounds(x_, y_ + kHeaderH + static_cast<int32_t>(i) * kRowH, w_, kRowH), "");
      rows_[i].onClick = [this, i]() { open(i); };
      list_.addChild(rows_[i]);
    }
    empty_ = tinymd::Label<RGB_T>(tinymd::Bounds(x_ + m, y_ + kHeaderH + 20, w_ - 2 * m, 20), "No messages",
                                  tinymd::TypographyRole::kBody, tinymd::TextAlign::kCenter);
    empty_.setOnBackground(true);
    view.addChild(title_);
    menu_.add("New message", [this]() { compose(); });
    menu_.add("Settings", [this]() {
      if (ctx_.showSettings) ctx_.showSettings();
    });
    menu_.begin(pages, view);
    view.addChild(list_);
    view.addChild(empty_);

    // ---- one conversation
    back_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + 2, y_ + 4, 56, 28), "< Back", tinymd::ButtonVariant::kText);
    back_.onClick = [this]() { showList(); };
    name_ = tinymd::Label<RGB_T>(tinymd::Bounds(x_ + 60, y_ + 4, w_ - 120, 28), "", tinymd::TypographyRole::kTitle,
                                 tinymd::TextAlign::kCenter);
    name_.setOnBackground(true);
    to_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x_ + m, y_ + 4, w_ - 2 * m - kPickW - 4, 28), nullptr,
                                   "To: name or number");
    pick_ = tinymd::IconButton<RGB_T>(tinymd::Bounds(x_ + w_ - m - kPickW, y_ + 0, kPickW, kPickW),
                                      drawContactsGlyph<RGB_T>);
    pick_.onClick = [this]() { showContactPicker(); };
    bubbles_ = tinymd::BubbleView<RGB_T>(tinymd::Bounds(x_, y_ + kHeaderH, w_, 10));
    text_ = tinymd::TextArea<RGB_T>(tinymd::Bounds(x_ + m, 0, w_ - 3 * m - kSendW, kInputH), nullptr, "Message");
    text_.setMaxLength(TINYSIP_MAX_TEXT_BYTES);
    send_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + w_ - m - kSendW, 0, kSendW, kSendH), "Send",
                                  tinymd::ButtonVariant::kFilled);
    send_.onClick = [this]() { send(); };
    cancel_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + w_ - 2 * m - 2 * kSendW - 8, 0, kSendW + 8, kSendH), "Cancel",
                                    tinymd::ButtonVariant::kOutlined);
    cancel_.onClick = [this]() { showList(); };
    view.addChild(back_);
    view.addChild(name_);
    view.addChild(to_);
    view.addChild(pick_);
    view.addChild(bubbles_);
    view.addChild(text_);
    view.addChild(send_);
    view.addChild(cancel_);
    // the keyboard covers the lower part of the conversation; the text field moves above it
    const int32_t keyboardRowH = keyboardRowHeight(h_, kHeaderH + 40 + kInputH + 8);
    keyboardH_ = 5 * keyboardRowH;
    keyboard_ = tinymd::Keyboard<RGB_T>(tinymd::Bounds(x_, y_ + h_ - keyboardH_, w_, keyboardH_));
    keyboard_.manage(to_);
    keyboard_.manage(text_);
    view.addChild(keyboard_);
    showList();
  }

  // ---- what the telephone tells the page

  /// A message came in: added to the conversation with its sender (a new one on top of the list)
  void received(const std::string& from, const std::string& text) {
    Message m;
    m.peer = nameOf(from);
    m.address = from;  // the answer goes where it came from
    m.text = text;
    m.unread = !(view.visible && chatOpen_ && SipMessageHistory::samePeer(currentName_, m.peer));
    Conversation& c = addMessage(m);
    if (m.unread) c.unread++;
    update();
  }

  /// The answer to a message sent to target: the oldest of its messages that is still sending
  void result(const std::string& target, int code) {
    auto& pending = ctx_.telephone.pendingMessages();  // kept by the telephone: answers come without a screen too
    for (size_t i = 0; i < pending.size(); i++) {
      if (pending[i].second != target) continue;
      const uint32_t id = pending[i].first;
      pending.erase(pending.begin() + static_cast<long>(i));
      if (id != 0) history_->setCode(id, code);
      for (auto& m : open_) {
        if (m.id == id) m.code = code;
      }
      update();
      return;
    }
  }

  // ---- what the user does (also used by the telephone and the tests)

  /// Opens the conversation with target (e.g. a contact), a new one when there is none
  void writeTo(const std::string& target) {
    const std::string address = addressOf(target);
    Conversation& c = conversationFor(nameOf(address), address);
    if (c.order == 0 || address.find('@') != std::string::npos) c.address = address;
    currentName_ = c.name;
    openCurrent();
    text_.focus();
  }

  /// Opens the conversation with name (e.g. from the notification of a new message); false when there
  /// is none
  bool showConversation(const std::string& name) {
    for (const auto& c : conversations_) {
      if (!SipMessageHistory::samePeer(c.name, name)) continue;
      currentName_ = c.name;
      openCurrent();
      return true;
    }
    return false;
  }

  /// True while the conversation with name is open
  bool isConversationOpen(const std::string& name) const {
    return chatOpen_ && !currentName_.empty() && SipMessageHistory::samePeer(currentName_, name);
  }

  /// Opens the conversation of row i of the list
  void open(size_t i) {
    const auto order = byRecent();
    if (i >= order.size()) return;
    currentName_ = conversations_[order[i]].name;
    openCurrent();
  }

  /// Starts a new conversation: the To field instead of the name
  void compose() {
    closeCurrent();
    to_.setText("");
    to_.setError("");
    chatOpen_ = true;
    layout();
    to_.focus();
  }

  /// The contacts icon next to To: lists the contacts (not this phone itself); a tap puts the name into
  /// To. Nothing happens without a new message.
  void showContactPicker() {
    if (!chatOpen_ || current() != nullptr) return;
    pickNames_.clear();
    for (const auto& row : ctx_.contacts.rows()) {
      if (row.sources & kSourceOwn) continue;  // this phone itself
      if (pickNames_.size() >= kTelephoneMaxContacts) break;
      pickNames_.push_back(row.name);
    }
    const size_t shown = std::max<size_t>(1, std::min(pickNames_.size(), kPickShown));
    const int32_t m = kTelephoneMargin;
    const int32_t pw = std::min<int32_t>(w_ - 2 * m, 200);
    picker_ = tinymd::Menu<RGB_T>(
        tinymd::Bounds(x_ + w_ - m - pw, y_ + kHeaderH, pw, static_cast<int32_t>(shown) * kPickRowH));
    picker_.onOutsideTap = [this]() { closeContactPicker(); };
    const auto rows = ctx_.contacts.rows();
    for (size_t i = 0; i < pickNames_.size(); i++) {
      std::string number;
      for (const auto& row : rows) {
        if (row.name == pickNames_[i] && !row.numbers().empty()) number = row.numbers().front().number;
      }
      pickRows_[i] = tinymd::ListItem<RGB_T>(picker_.itemRect(static_cast<int>(i), kPickRowH), pickNames_[i].c_str());
      if (number.size() && number != pickNames_[i]) pickRows_[i].setSupportingText(number.c_str());
      pickRows_[i].onClick = [this, i]() { pickContact(i); };
      picker_.addItem(pickRows_[i]);
    }
    if (pickNames_.empty()) {
      pickRows_[0] = tinymd::ListItem<RGB_T>(picker_.itemRect(0, kPickRowH), "No contacts");
      pickRows_[0].onClick = [this]() { closeContactPicker(); };
      picker_.addItem(pickRows_[0]);
    }
    keyboard_.hide();
    pickerShown_ = true;
    if (ctx_.screen) ctx_.screen->presentDialog(picker_);
    layout();
  }

  /// Row i of the contact list: its name goes into To, and the text is next
  void pickContact(size_t i) {
    if (i >= pickNames_.size()) return;
    to_.setText(pickNames_[i].c_str());
    to_.setError("");
    closeContactPicker();
    text_.focus();
  }

  /// True while the contact list of the contacts icon is open
  bool isContactPickerShown() const { return pickerShown_; }

  /// The names the contact list shows (after showContactPicker())
  const std::vector<std::string>& pickerNames() const { return pickNames_; }

  /// The To field of a new message (its text)
  const std::string& toText() const { return to_.text(); }

  /// Back to the list of conversations
  void showList() {
    closeCurrent();
    chatOpen_ = false;
    keyboard_.hide();
    to_.blur();
    text_.blur();
    layout();
  }

  /// Sends the text to the open conversation (or to the address of To); false when there is no
  /// address or no text, or the client refused it (the message is then listed as Not sent)
  bool send() {
    const std::string text = text_.text();
    if (trim(text).empty()) return false;
    Conversation* c = current();
    if (c == nullptr) {  // a new conversation: To says with whom
      const std::string target = trim(to_.text());
      if (target.empty()) {
        to_.setError("Enter a name");
        ctx_.invalidate();
        return false;
      }
      const std::string address = addressOf(target);
      c = &conversationFor(nameOf(address), address);
      c->address = address;
      currentName_ = c->name;
    }
    Message m;
    m.peer = c->name;
    m.address = c->address;
    m.outgoing = true;
    m.text = text;
    const bool sent = ctx_.client.sendMessage(String(m.address.c_str()), String(text.c_str()));
    m.code = sent ? 0 : -1;
    if (sent) text_.setText("");
    const uint32_t id = addMessage(m).order;
    if (sent) ctx_.telephone.pendingMessages().push_back({id, m.address});
    keyboard_.hide();
    text_.blur();
    layout();
    return sent;
  }

  /// The name of a conversation for an address ("bob@192.168.1.23:5062" -> "bob")
  static std::string conversationName(const std::string& address) { return nameOf(address); }

  /// Sets the text of the message being written (used by the screenshot driver)
  void setText(const char* text) { text_.setText(text); }

  // ---- state

  /// Messages not read yet, in all conversations
  size_t unread() const {
    size_t n = 0;
    for (const auto& c : conversations_) n += c.unread;
    return n;
  }

  /// The unread counts of each conversation (by name): given to the telephone when the screen goes
  std::vector<std::pair<std::string, size_t>> unreadByConversation() const {
    std::vector<std::pair<std::string, size_t>> out;
    for (const auto& c : conversations_) {
      if (c.unread > 0) out.push_back({c.name, c.unread});
    }
    return out;
  }

  /// Adds unread messages that the history does not mark (the ones of Telephone::takeUnread() are in the
  /// history: setHistory() counts them)
  void addUnread(const std::vector<std::pair<std::string, size_t>>& unread) {
    for (const auto& u : unread) {
      for (auto& c : conversations_) {
        if (SipMessageHistory::samePeer(c.name, u.first)) c.unread += u.second;
      }
    }
    layout();
  }

  /// The page is shown: the open conversation is read
  void shown() {
    if (chatOpen_ && current()) markShown(*current());
    layout();
  }

  /// True while one conversation (or a new one) is shown instead of the list
  bool isConversationOpen() const { return chatOpen_; }

  /// The rows of the list, in the order the conversations were started
  const std::vector<Conversation>& conversations() const { return conversations_; }

  /// The messages of the open conversation (empty with the list); the others are in the history
  const std::vector<Message>& openMessages() const { return open_; }

  /// Hides the on-screen keyboard (when another page is shown)
  void hideKeyboard() {
    keyboard_.hide();
    layout();
  }

  /// Call from update(): the text field follows the keyboard, the times in the list are updated
  void tick(uint32_t nowMs) {
    if (keyboard_.visible != keyboardShown_) layout();
    if (view.visible && !chatOpen_ && nowMs - lastListMs_ >= 30000) {
      lastListMs_ = nowMs;
      layout();
    }
  }

 private:
  static constexpr int32_t kHeaderH = 36;
  static constexpr int32_t kRowH = 56;
  static constexpr int32_t kInputH = 56;  // the text: about 3 lines
  static constexpr int32_t kSendW = 60;
  static constexpr int32_t kSendH = 30;
  static constexpr int32_t kPickW = 36;      // the contacts icon next to To
  static constexpr int32_t kPickRowH = 44;   // a row of the contact list
  static constexpr size_t kPickShown = 5;    // rows shown at once: the list scrolls
  static constexpr size_t kPreviewBytes = 48;  // of the last message, in the list

  static std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) b++;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) e--;
    return s.substr(b, e - b);
  }

  static std::string lower(std::string s) {
    for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
  }

  // the name of an address: "bob@192.168.1.23:5062" -> "bob"
  static std::string nameOf(const std::string& address) { return peerNameOf(String(address.c_str())); }

  // A contact's name becomes what a tap on it dials (without a server: "bob@192.168.1.23:5062", the
  // address discovery found); anything else is used as typed
  std::string addressOf(const std::string& target) const {
    if (target.find('@') != std::string::npos) return target;
    for (const auto& row : ctx_.contacts.rows()) {
      if (lower(row.name) == lower(target)) return row.dialTarget();
    }
    return target;
  }

  // the row of the conversation with name; a new one (the oldest row goes when there are too many: the
  // history drops its messages too)
  Conversation& conversationFor(const std::string& name, const std::string& address) {
    for (auto& c : conversations_) {
      if (SipMessageHistory::samePeer(c.name, name)) return c;
    }
    if (conversations_.size() >= kMaxConversations) {
      size_t oldest = 0;
      for (size_t i = 1; i < conversations_.size(); i++) {
        if (conversations_[i].order < conversations_[oldest].order) oldest = i;
      }
      conversations_.erase(conversations_.begin() + static_cast<long>(oldest));
    }
    Conversation c;
    c.name = name;
    c.address = address;
    conversations_.push_back(c);
    return conversations_.back();
  }

  Conversation* current() {
    if (currentName_.empty()) return nullptr;
    for (auto& c : conversations_) {
      if (SipMessageHistory::samePeer(c.name, currentName_)) return &c;
    }
    return nullptr;
  }

  // Keeps a message: in the history, in its row, and in the open conversation when it is the one
  Conversation& addMessage(Message m) {
    Conversation& c = conversationFor(m.peer, m.address);
    m.id = history_->add(m);
    if (m.id == 0) SIP_LOG_WARN("MessagesPage", "the message cannot be kept");
    c.address = m.address;
    c.preview = previewOf(m.text);
    c.lastOutgoing = m.outgoing;
    c.lastMs = millis();
    c.timeKnown = true;
    c.lastTime = m.time;
    c.order = m.id != 0 ? m.id : c.order + 1;
    if (chatOpen_ && &c == current()) {
      if (open_.size() >= kMaxMessages) open_.erase(open_.begin());
      open_.push_back(m);
    }
    return c;
  }

  // The rows of the list from the history (at start, or with another history)
  void reload() {
    conversations_.clear();
    history_->forEach([this](const Message& m) {
      Conversation& c = conversationFor(m.peer, m.address);
      c.address = m.address;
      c.preview = previewOf(m.text);
      c.lastOutgoing = m.outgoing;
      c.order = m.id;
      c.lastTime = m.time;
      if (m.unread) c.unread++;
      return true;
    });
    if (chatOpen_ && current()) loadOpen();
    layout();
  }

  // The messages of the open conversation from the history
  void loadOpen() {
    open_.clear();
    history_->forEach([this](const Message& m) {
      if (!SipMessageHistory::samePeer(m.peer, currentName_)) return true;
      if (open_.size() >= kMaxMessages) open_.erase(open_.begin());
      open_.push_back(m);
      return true;
    });
  }

  // The conversation is closed: its messages leave the RAM; a row without messages (writeTo() and
  // Back) goes
  void closeCurrent() {
    open_.clear();
    open_.shrink_to_fit();
    for (size_t i = 0; i < conversations_.size(); i++) {
      if (conversations_[i].order == 0) conversations_.erase(conversations_.begin() + static_cast<long>(i--));
    }
    currentName_.clear();
    shownMessages_ = static_cast<size_t>(-1);
  }

  // the start of a text for the list (whole UTF-8 characters)
  static std::string previewOf(const std::string& message) {
    std::string text = message;
    for (auto& ch : text) {  // one line in the list
      if (ch == '\n' || ch == '\r') ch = ' ';
    }
    if (text.size() <= kPreviewBytes) return text;
    size_t n = kPreviewBytes;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) n--;
    return text.substr(0, n);
  }

  // the indexes of the conversations, the latest message first
  std::vector<size_t> byRecent() const {
    std::vector<size_t> order(conversations_.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [this](size_t a, size_t b) {
      return conversations_[a].order > conversations_[b].order;
    });
    return order;
  }

  void openCurrent() {
    open_.clear();
    chatOpen_ = true;
    loadOpen();
    if (current()) markShown(*current());
    if (ctx_.updateTabs) ctx_.updateTabs();
    layout();
  }

  // something changed: the list or the open conversation is shown again
  void update() {
    if (ctx_.updateTabs) ctx_.updateTabs();  // the unread mark of the tab
    layout();
  }

  // one of 4 avatar colors for a name (the same name has always the same)
  static int colorOf(const std::string& name) {
    uint32_t h = 0;
    for (char ch : lower(name)) h = h * 31 + static_cast<unsigned char>(ch);
    return static_cast<int>(h % 4);
  }

  // closes the contact list of the contacts icon
  void closeContactPicker() {
    if (pickerShown_ && ctx_.screen) ctx_.screen->dismissDialog();
    pickerShown_ = false;
    layout();
  }

  // the conversation is shown: its messages are read (also in the history)
  void markShown(Conversation& c) {
    if (c.unread == 0) return;
    c.unread = 0;
    history_->markRead(c.name);
  }

  // how long ago the last message of c came or was sent: "" when it is not known
  static std::string agoOf(const Conversation& c, uint32_t nowMs, uint32_t nowTime) {
    if (c.lastTime != 0 && nowTime >= c.lastTime) return agoSeconds(nowTime - c.lastTime);  // the clock
    if (c.timeKnown) return ago(nowMs - c.lastMs);  // since the phone started
    return "";
  }

  static std::string ago(uint32_t ms) { return agoSeconds(ms / 1000); }

  static std::string agoSeconds(uint32_t s) {
    if (s < 60) return "now";
    if (s < 3600) return std::to_string(s / 60) + " min";
    if (s < 86400) return std::to_string(s / 3600) + " h";
    return std::to_string(s / 86400) + " d";
  }

  static const char* stateOf(const Message& msg) {
    if (msg.code == 0) return "Sending";
    if (msg.code == -1) return "Not sent";
    if (msg.code == 202) return "Stored";
    if (msg.code >= 200 && msg.code < 300) return "Delivered";
    return nullptr;  // failed: the code is shown
  }

  // shows the list or the conversation, laid out for the keyboard
  void layout() {
    keyboardShown_ = keyboard_.visible;
    const bool list = !chatOpen_;
    title_.visible = list;
    menu_.button.visible = list;
    list_.visible = list;
    Conversation* c = current();
    const bool composing = !list && c == nullptr;  // a new message
    back_.visible = !list && !composing;
    bubbles_.visible = !list && !composing;
    text_.visible = !list;
    send_.visible = !list;
    cancel_.visible = composing;
    name_.visible = !list && c != nullptr;
    to_.visible = composing;
    pick_.visible = composing;
    empty_.visible = false;
    const int32_t m = kTelephoneMargin;
    const int32_t bottom = keyboardShown_ ? y_ + h_ - keyboardH_ : y_ + h_;  // above the keyboard while typing
    if (list) {
      fillList();
    } else if (composing) {
      // To, the text right below it (all the room that is left), then Cancel and Send
      const int32_t textY = y_ + kHeaderH + 4;
      const int32_t buttonsY = bottom - kSendH - 4;
      text_.bounds = tinymd::Bounds(x_ + m, textY, w_ - 2 * m, std::max<int32_t>(kSendH, buttonsY - 6 - textY));
      send_.bounds.y = buttonsY;
      cancel_.bounds.y = buttonsY;
      bubbles_.clear();
    } else {
      // the conversation: the text at the bottom with Send next to it
      const int32_t inputY = bottom - kInputH - 4;
      text_.bounds = tinymd::Bounds(x_ + m, inputY, w_ - 3 * m - kSendW, kInputH);
      send_.bounds.y = inputY + kInputH - kSendH;  // at the bottom of the text
      bubbles_.bounds = tinymd::Bounds(x_, y_ + kHeaderH, w_, inputY - 4 - (y_ + kHeaderH));
      if (c) {
        name_.setText(c->name.c_str());
        fillBubbles();
      } else {
        bubbles_.clear();
      }
    }
    ctx_.invalidate();
  }

  void fillList() {
    const auto order = byRecent();
    const uint32_t now = millis();
    const uint32_t nowTime = SipMessageHistory::now();
    for (size_t i = 0; i < kMaxConversations; i++) {
      tinymd::ListItem<RGB_T>& row = rows_[i];
      row.visible = i < order.size();
      if (!row.visible) continue;
      const Conversation& c = conversations_[order[i]];
      const std::string preview = (c.lastOutgoing ? "You: " : "") + c.preview;
      const std::string initial(
          1, static_cast<char>(std::toupper(static_cast<unsigned char>(c.name.empty() ? '?' : c.name[0]))));
      row.setLeadingText(initial.c_str());
      row.setTitle(c.name.c_str());
      row.setSupportingText(preview.c_str());
      // the time over a badge with the number of unread messages
      row.setTrailingText(agoOf(c, now, nowTime).c_str());
      const std::string count = c.unread > 9 ? std::string("9+") : std::to_string(c.unread);
      row.setBadge(c.unread ? count.c_str() : "");
      if (ctx_.screen != nullptr) {  // each name has its color
        const auto& colors = ctx_.screen->theme().colors;
        switch (colorOf(c.name)) {
          case 0: row.setLeadingColors(colors.primaryContainer, colors.onPrimaryContainer); break;
          case 1: row.setLeadingColors(colors.secondaryContainer, colors.onSecondaryContainer); break;
          case 2: row.setLeadingColors(colors.primary, colors.onPrimary); break;
          default: row.setLeadingColors(colors.secondary, colors.onSecondary); break;
        }
      }
    }
    empty_.visible = order.empty();
  }

  void fillBubbles() {
    // the bubbles are made again: the view stays where it was scrolled to, unless a message was added
    // (then it shows the newest)
    const bool same = open_.size() == shownMessages_;
    const int32_t scroll = bubbles_.scrollOffset();
    shownMessages_ = open_.size();
    bubbles_.clear();
    size_t lastOut = open_.size();
    for (size_t i = 0; i < open_.size(); i++) {
      if (open_[i].outgoing) lastOut = i;
    }
    for (size_t i = 0; i < open_.size(); i++) {
      const Message& msg = open_[i];
      const size_t b =
          bubbles_.add(msg.text.c_str(), msg.outgoing ? tinymd::BubbleSide::kEnd : tinymd::BubbleSide::kStart);
      if (!msg.outgoing) continue;
      const char* state = stateOf(msg);
      if (state == nullptr) {  // a failure is shown under every message it happened to
        const std::string failed = "Failed (" + std::to_string(msg.code) + ")";
        bubbles_.setCaption(b, failed.c_str());
      } else if (i == lastOut || msg.code == -1) {
        bubbles_.setCaption(b, state);
      }
    }
    if (same && scroll != 0) bubbles_.scrollBy(scroll);
  }

  TelephoneContext<RGB_T>& ctx_;
  int32_t x_ = 0, y_ = 0, w_ = 0, h_ = 0;
  // the list
  tinymd::Label<RGB_T> title_;
  PageMenu<RGB_T> menu_{ctx_};  // the menu icon in the title row: New message, Settings
  tinymd::Container<RGB_T> list_;
  tinymd::ListItem<RGB_T> rows_[kMaxConversations];
  tinymd::Label<RGB_T> empty_;
  // the conversation
  tinymd::Button<RGB_T> back_;
  tinymd::Label<RGB_T> name_;
  tinymd::TextField<RGB_T> to_;
  tinymd::IconButton<RGB_T> pick_;  // the contacts icon next to To
  tinymd::Menu<RGB_T> picker_;      // the contacts it lists
  tinymd::ListItem<RGB_T> pickRows_[kTelephoneMaxContacts];
  std::vector<std::string> pickNames_;  // the names of the rows
  tinymd::BubbleView<RGB_T> bubbles_;
  tinymd::TextArea<RGB_T> text_;
  tinymd::Button<RGB_T> send_;
  tinymd::Button<RGB_T> cancel_;  // a new message: back to the list
  tinymd::Keyboard<RGB_T> keyboard_;
  int32_t keyboardH_ = 0;
  bool keyboardShown_ = false;
  // the data
  SipRamMessageHistory ramHistory_{kMaxMessages, kMaxConversations};
  SipMessageHistory* history_ = &ramHistory_;
  std::vector<Conversation> conversations_;  // the rows of the list
  std::vector<Message> open_;                // the messages of the open conversation
  std::string currentName_;  // the open conversation ("" with the list, or a new one)
  bool chatOpen_ = false;
  bool pickerShown_ = false;
  uint32_t lastListMs_ = 0;
  size_t shownMessages_ = static_cast<size_t>(-1);  // the bubbles show that many (see fillBubbles())
};

}  // namespace tinysip
