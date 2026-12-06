#pragma once
// The messages page: text messages (SIP MESSAGE, see docs/text-messages.md), as conversations.
//
//   List          one row per conversation: the name, the last message ("You: ..." for one that
//                 was sent), how long ago, and a badge with the number of unread messages. The newest conversation is on top. New starts a conversation.
//   Conversation  Back, the name, and the messages as bubbles (tinymd::BubbleView): the ones that
//                 came in on the left, the ones sent on the right, the newest at the bottom; drag to
//                 see the older ones. Under the last message sent its state: Sending, Delivered,
//                 Stored (the server keeps it for a user that is offline), Failed (404) or Not sent.
//                 The text field and Send are at the bottom, above the keyboard while typing.
//
// A conversation is the other side's name: "bob" from the server and "bob@192.168.1.23:5062" without
// one are the same conversation, and the answer goes to the address it last came from. The messages
// are kept in RAM only: the last kMaxMessages of the last kMaxConversations conversations.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "TinySIP/gui/client/TelephoneContext.h"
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

  static constexpr size_t kMaxConversations = 10;
  static constexpr size_t kMaxMessages = 30;  // per conversation

  /// One message of a conversation
  struct Message {
    bool outgoing = false;
    std::string text;
    int code = 0;  // outgoing: 0 while sending, -1 not sent, then the answer (200, 202, 404, ...)
  };

  /// The messages with one other side
  struct Conversation {
    std::string name;     // as shown (the user part of the address)
    std::string address;  // where an answer goes (what sendMessage() takes)
    std::vector<Message> messages;
    size_t unread = 0;
    uint32_t lastMs = 0;  // millis() of the last message
    uint32_t order = 0;   // the list is sorted by it: higher for a later message
  };

  /// Creates the page on the telephone's context.
  explicit MessagesPage(TelephoneContext<RGB_T>& ctx) : ctx_(ctx) {}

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
    newButton_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + w_ - m - 56, y_ + 4, 56, 28), "New",
                                       tinymd::ButtonVariant::kText);
    newButton_.onClick = [this]() { compose(); };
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
    view.addChild(newButton_);
    view.addChild(list_);
    view.addChild(empty_);

    // ---- one conversation
    back_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + 2, y_ + 4, 56, 28), "< Back", tinymd::ButtonVariant::kText);
    back_.onClick = [this]() { showList(); };
    name_ = tinymd::Label<RGB_T>(tinymd::Bounds(x_ + 60, y_ + 4, w_ - 120, 28), "", tinymd::TypographyRole::kTitle,
                                 tinymd::TextAlign::kCenter);
    name_.setOnBackground(true);
    to_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x_ + 60, y_ + 4, w_ - 60 - m, 28), nullptr, "To: name or number");
    bubbles_ = tinymd::BubbleView<RGB_T>(tinymd::Bounds(x_, y_ + kHeaderH, w_, 10));
    text_ = tinymd::TextField<RGB_T>(tinymd::Bounds(x_ + m, 0, w_ - 3 * m - kSendW, kInputH), nullptr, "Message");
    text_.setMaxLength(TINYSIP_MAX_TEXT_BYTES);
    send_ = tinymd::Button<RGB_T>(tinymd::Bounds(x_ + w_ - m - kSendW, 0, kSendW, kInputH), "Send",
                                  tinymd::ButtonVariant::kFilled);
    send_.onClick = [this]() { send(); };
    view.addChild(back_);
    view.addChild(name_);
    view.addChild(to_);
    view.addChild(bubbles_);
    view.addChild(text_);
    view.addChild(send_);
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
    Conversation& c = conversationFor(from);
    c.address = from;  // the answer goes where it came from
    Message msg;
    msg.text = text;
    add(c, msg);
    if (!(view.visible && chatOpen_ && &c == current())) c.unread++;
    update();
  }

  /// The answer to a message sent to target: the oldest of its messages that is still sending
  void result(const std::string& target, int code) {
    for (auto& c : conversations_) {
      if (c.address != target) continue;
      for (auto& msg : c.messages) {
        if (msg.outgoing && msg.code == 0) {
          msg.code = code;
          update();
          return;
        }
      }
    }
  }

  // ---- what the user does (also used by the telephone and the tests)

  /// Opens the conversation with target (e.g. a contact), a new one when there is none
  void writeTo(const std::string& target) {
    const std::string address = addressOf(target);
    Conversation& c = conversationFor(address);
    if (c.messages.empty() || address.find('@') != std::string::npos) c.address = address;
    currentName_ = c.name;
    openCurrent();
    text_.focus();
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
    currentName_.clear();
    to_.setText("");
    to_.setError("");
    chatOpen_ = true;
    layout();
    to_.focus();
  }

  /// Back to the list of conversations
  void showList() {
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
      c = &conversationFor(addressOf(target));
      c->address = addressOf(target);
      currentName_ = c->name;
    }
    Message msg;
    msg.outgoing = true;
    msg.text = text;
    const bool sent = ctx_.client.sendMessage(String(c->address.c_str()), String(text.c_str()));
    msg.code = sent ? 0 : -1;
    if (sent) text_.setText("");
    add(*c, msg);
    keyboard_.hide();
    text_.blur();
    layout();
    return sent;
  }

  /// Sets the text of the message being written (used by the screenshot driver)
  void setText(const char* text) { text_.setText(text); }

  // ---- state

  /// Messages not read yet, in all conversations
  size_t unread() const {
    size_t n = 0;
    for (const auto& c : conversations_) n += c.unread;
    return n;
  }

  /// The page is shown: the open conversation is read
  void shown() {
    if (chatOpen_ && current()) current()->unread = 0;
    layout();
  }

  /// True while one conversation (or a new one) is shown instead of the list
  bool isConversationOpen() const { return chatOpen_; }

  /// The conversations, in the order they were started
  const std::vector<Conversation>& conversations() const { return conversations_; }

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
  static constexpr int32_t kInputH = 30;
  static constexpr int32_t kSendW = 60;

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

  // the conversation with the name of address; a new one (the oldest is dropped when there are too many)
  Conversation& conversationFor(const std::string& address) {
    const std::string name = nameOf(address);
    for (auto& c : conversations_) {
      if (lower(c.name) == lower(name)) return c;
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
    c.lastMs = millis();
    c.order = ++order_;
    conversations_.push_back(c);
    return conversations_.back();
  }

  Conversation* current() {
    if (currentName_.empty()) return nullptr;
    for (auto& c : conversations_) {
      if (lower(c.name) == lower(currentName_)) return &c;
    }
    return nullptr;
  }

  void add(Conversation& c, const Message& msg) {
    if (c.messages.size() >= kMaxMessages) c.messages.erase(c.messages.begin());
    c.messages.push_back(msg);
    c.lastMs = millis();
    c.order = ++order_;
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
    chatOpen_ = true;
    if (current()) current()->unread = 0;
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

  static std::string ago(uint32_t ms) {
    const uint32_t s = ms / 1000;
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
    newButton_.visible = list;
    list_.visible = list;
    back_.visible = !list;
    bubbles_.visible = !list;
    text_.visible = !list;
    send_.visible = !list;
    Conversation* c = current();
    name_.visible = !list && c != nullptr;
    to_.visible = !list && c == nullptr;
    empty_.visible = false;
    if (list) {
      fillList();
    } else {
      // the text field at the bottom, or above the keyboard while typing
      const int32_t inputY = (keyboardShown_ ? y_ + h_ - keyboardH_ : y_ + h_) - kInputH - 4;
      text_.bounds.y = inputY;
      send_.bounds.y = inputY;
      bubbles_.bounds = tinymd::Bounds(x_, y_ + kHeaderH, w_, inputY - 4 - (y_ + kHeaderH));
      if (c) {
        name_.setText(c->name.c_str());
        fillBubbles(*c);
      } else {
        bubbles_.clear();
      }
    }
    ctx_.invalidate();
  }

  void fillList() {
    const auto order = byRecent();
    const uint32_t now = millis();
    for (size_t i = 0; i < kMaxConversations; i++) {
      tinymd::ListItem<RGB_T>& row = rows_[i];
      row.visible = i < order.size();
      if (!row.visible) continue;
      const Conversation& c = conversations_[order[i]];
      std::string preview;
      if (!c.messages.empty()) {
        const Message& last = c.messages.back();
        preview = (last.outgoing ? "You: " : "") + last.text;
      }
      const std::string initial(
          1, static_cast<char>(std::toupper(static_cast<unsigned char>(c.name.empty() ? '?' : c.name[0]))));
      row.setLeadingText(initial.c_str());
      row.setTitle(c.name.c_str());
      row.setSupportingText(preview.c_str());
      // the time over a badge with the number of unread messages
      row.setTrailingText(ago(now - c.lastMs).c_str());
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

  void fillBubbles(const Conversation& c) {
    // the bubbles are made again: the view stays where it was scrolled to, unless a message was added
    // to this conversation (then it shows the newest)
    const bool same = &c == shownConversation_ && c.messages.size() == shownMessages_;
    const int32_t scroll = bubbles_.scrollOffset();
    shownConversation_ = &c;
    shownMessages_ = c.messages.size();
    bubbles_.clear();
    size_t lastOut = c.messages.size();
    for (size_t i = 0; i < c.messages.size(); i++) {
      if (c.messages[i].outgoing) lastOut = i;
    }
    for (size_t i = 0; i < c.messages.size(); i++) {
      const Message& msg = c.messages[i];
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
  tinymd::Button<RGB_T> newButton_;
  tinymd::Container<RGB_T> list_;
  tinymd::ListItem<RGB_T> rows_[kMaxConversations];
  tinymd::Label<RGB_T> empty_;
  // the conversation
  tinymd::Button<RGB_T> back_;
  tinymd::Label<RGB_T> name_;
  tinymd::TextField<RGB_T> to_;
  tinymd::BubbleView<RGB_T> bubbles_;
  tinymd::TextField<RGB_T> text_;
  tinymd::Button<RGB_T> send_;
  tinymd::Keyboard<RGB_T> keyboard_;
  int32_t keyboardH_ = 0;
  bool keyboardShown_ = false;
  // the data
  std::vector<Conversation> conversations_;
  std::string currentName_;  // the open conversation ("" with the list, or a new one)
  bool chatOpen_ = false;
  uint32_t lastListMs_ = 0;
  uint32_t order_ = 0;  // counts the messages, for the order of the list
  const Conversation* shownConversation_ = nullptr;  // the bubbles show it (see fillBubbles())
  size_t shownMessages_ = 0;
};

}  // namespace tinysip
