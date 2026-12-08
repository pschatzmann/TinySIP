# Text messages on the telephone screen

The telephone screen (`TelephoneGUI`, see [Telephone GUI](telephone-gui.md)) has a **Messages** tab
to read and write text messages. The messages are SIP MESSAGE requests (RFC 3428), sent and received
by `SipClient`: see [Text messages](text-messages.md) for the protocol, the routing and what the
server does with messages for users that are offline.

## Turning it on

Calls and messages are switched on separately, before `begin()`:

```cpp
TelephoneGUI<RGB565> gui(telephone);

void setup() {
  gui.setTelephoneActive(true);   // the Phone tab and the calls
  gui.setMessagesActive(true);    // the Messages tab
  gui.begin(app.screen(), bounds);
}
```

| Telephone | Messages | Tabs | Behaviour |
|---|---|---|---|
| on | on | Phone, Messages, Contacts, Log | calls and messages |
| on | off | Phone, Contacts, Log | an incoming MESSAGE gets 405 Method Not Allowed |
| off | on | Messages, Contacts, Log | an incoming call gets 403; a tap on a contact opens a conversation with it |
| off | off | as on / off | not allowed: the telephone is turned on and an error is logged |

The `TelephoneGUI` example sets them with `TELEPHONE_ACTIVE` and `MESSAGES_ACTIVE` at the top of the
sketch. The settings page is in the menu of the Contacts page, so there is room for both tabs.

## The list of conversations

![The list of conversations](images/telephone-messages.png)

*The list: unread messages from `dave` and `carol`; the last message to `bob` was sent by this phone.*

- One row per conversation, the latest on top: the first letter of the name, the name, the last
  message (`You: ...` when this phone sent it) and how long ago (`now`, `5 min`, `2 h`, `1 d`).
- A conversation with unread messages has a badge with their number under the time. While any
  message is unread the tab says **Messages\***.
- **New message** (in the menu at the right of the title) starts a conversation: at the top a **To**
  field for a name, a number or an address, and the contacts icon next to it, which lists the contacts
  (not this phone itself; the list scrolls): a tap puts the name into **To**. The text is right below
  and takes the room that is left (less while the keyboard is shown); **Cancel** (back to the list)
  and **Send** are under it. Once sent, the conversation is shown.
- A tap on a row opens the conversation.

## A new message on another page

A message that comes in plays a short tone of two beeps (with the volume of the ringtone; not during a
call, and not while a call rings: `Telephone::setMessageTone(false)` turns it off). On any page but
Messages a bar above the tabs shows the sender and the start of the text for 5 s; **Open** shows the
conversation.

## A conversation

![A conversation](images/telephone-conversation.png)

*The conversation with `bob`: the last message is still on its way.*

- The messages are bubbles: the ones that came in on the left, the ones sent on the right (in the
  accent color), the newest at the bottom. Drag up and down to see the older ones; a new message
  scrolls the view to the bottom.
- Under the last message sent is its state:

  | State | Meaning |
  |---|---|
  | Sending | the request is sent, no final answer yet |
  | Delivered | the other phone answered 2xx |
  | Stored | the server keeps it (202) and delivers it when the user registers |
  | Not sent | the client did not take it (not started, no server for a name, too long) |
  | Failed (code) | any other final answer, e.g. 404 (no such user) or 408 (no answer); shown under each message it happened to |

- The text and **Send** are at the bottom. While the keyboard is shown they move above it. The text has
  several lines: **Enter** on the keyboard adds a line, **Done** closes the keyboard. The list shows
  the start of a message on one line. A text is at most `TINYSIP_MAX_TEXT_BYTES` (800) bytes.
- **< Back** returns to the list.

## Who a conversation is with

A conversation is the other side's **name** (case is ignored):

- `bob` (through the server) and `bob@192.168.1.23:5062` (straight from the phone, without a server)
  are the same conversation.
- An answer goes to the address the last message came from, so a message that came through the
  server is answered through the server.
- Writing to a contact (a tap on it when the telephone is off, or its name in **To**) uses the
  address a call to the contact would use: in direct mode the address that discovery found.

## Limits

- The messages are kept in `/messages.json` in the storage of the telephone (`setStorage()`, see
  [Storage of the files](storage.md)): the SD card in the example, the working directory on the desktop (`SipFileMessageHistory`, `src/TinySIP/client/SipMessageHistory.h`). Only
  the list of conversations and the open conversation are in RAM. Without storage they are kept in RAM
  (`SipRamMessageHistory`) and a restart loses them.
- The file keeps the last 30 messages of each conversation and the last 10 conversations
  (`MessagesPage::kMaxMessages`, `kMaxConversations`); the conversation with the oldest last message
  is dropped for a new one. Each change writes the file again (through `/messages.json.tmp`).
- Each message has its time and its unread mark in the file: after a restart the badges are back, and
  opening a conversation clears its mark in the file too. The time is `time()` (seconds since 1970),
  which is known only once the sketch set the clock (e.g. `configTime(0, 0, "pool.ntp.org")` on the
  ESP32; `SipMessageHistory::setClock()` sets another clock). Without a clock the list shows how long
  ago only for the messages since the start. A message that was still being sent when the phone stopped
  shows as not sent.
- Messages that come while the phone is off are kept by the server only when the phone has an
  account there (see [Text messages](text-messages.md#the-server)). In direct mode the other phone
  must be on.
- The sender's name is what the message's From says: it is not authenticated. **Calls: contacts**
  applies to calls, not to messages.
- No delivery or read receipts beyond the SIP answer, no group conversations, plain text only.

## API

`gui.messagesPage()` gives the page (`MessagesPage<RGB_T>`, in `src/TinySIP/gui/client/MessagesPage.h`).
The GUI connects it to the client; the methods are public for sketches and tests:

| Method | Does |
|---|---|
| `received(from, text)` | adds a message that came in (the GUI calls it from `SipClient::onMessage`) |
| `result(target, code)` | the final answer to the oldest message to `target` that is still sending (from `onMessageResult`) |
| `writeTo(target)` | opens the conversation with `target` (a new one when there is none) |
| `compose()`, `open(row)`, `showList()` | New, a tap on a row, Back |
| `showContactPicker()`, `pickContact(i)` | the contacts icon next to **To**, and a tap on a contact |
| `showConversation(name)` | opens the conversation with `name` (the **Open** of a notification) |
| `setText(text)`, `send()` | the text field and Send; `send()` is `false` when nothing was sent |
| `unread()`, `conversations()`, `isConversationOpen()` | the state |
| `setHistory(history)` | where the messages are kept: a `SipFileMessageHistory` (the GUI uses `/messages.json` when it has storage) or a `SipRamMessageHistory` (the default) |

The bubbles are `tinymd::Bubble` and `tinymd::BubbleView` of TinyMaterialDesign; the rows are
`tinymd::ListItem`.

## Tests and pictures

- `tests/test_telephone_store.cpp` tests the page without a screen: grouping by name, unread
  counts, a message that cannot be sent, the limits, and the messages file.
- `tests/test_loopback.cpp` tests the messages themselves between clients and the server.
- The pictures come from the screen test: `TEL_HOOK=messages` (the list) and
  `TEL_HOOK=conversation` (the conversation with bob) with `tinysip_telephone_screen_test`;
  `TEL_HOOK=compose` (a new message with two lines), `picker` (the contacts of the contacts icon) and
  `notify` (a message comes in on the phone page) show the rest. Run it in
  an empty folder: it writes `config.json`, `contacts.json`, `messages.json` and `telephone-screen.bmp` where it runs.
