// The addresses added by hand in the telephone GUI are saved as JSON and loaded back.

#include "TestHarness.h"
#include "TinySIP.h"
#include "TinySIP/gui/client/TelephoneGUI.h"
#include "AudioTools/CoreAudio/AnalogAudioStream.h"
#include <string.h>
#include <unistd.h>
#include <SD_MMC.h>

using namespace tinysip;

// the audio of the telephone (the tests use no sound)
audio_tools::AnalogAudioStream microphone;
audio_tools::AnalogAudioStream speaker;

TEST_CASE(manual_contacts_survive_save_and_load) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  CHECK(phone.addContact("bob"));
  CHECK(phone.addContact("carol"));

  StringPrint out;
  CHECK(phone.saveContacts(out));

  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.loadContacts(out.text));
  std::vector<PhoneContact> rows = restarted.contactList();
  CHECK(rows.size() == 2);
  CHECK(rows.size() == 2 && rows[0].name == "bob" && rows[0].has(kSourceManual));
  CHECK(rows.size() == 2 && rows[1].name == "carol" && rows[1].has(kSourceManual));
}

TEST_CASE(malformed_contacts_document_is_refused) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(!phone.loadContacts("{\"contacts\":[", 13));
  CHECK(phone.contactList().empty());
}


TEST_CASE(contact_numbers_are_labelled_and_the_first_is_dialed) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  phone.addContact("bob");
  std::vector<ContactNumber> list;
  ContactNumber mobile;
  mobile.label = "mobile";
  mobile.number = "bob-mobile";
  ContactNumber work;
  work.label = "work";
  work.number = "bob-work";
  list.push_back(mobile);
  list.push_back(work);
  CHECK(phone.setContactNumbers("bob", list));
  std::vector<PhoneContact> rows = phone.contactList();
  CHECK(rows.size() == 1);
  if (rows.size() != 1) return;
  std::vector<ContactNumber> numbers = rows[0].numbers();
  CHECK(numbers.size() == 2);
  if (numbers.size() != 2) return;
  CHECK_STR(numbers[0].label.c_str(), "mobile");
  CHECK_STR(numbers[1].number.c_str(), "bob-work");
  CHECK_STR(rows[0].dialTarget().c_str(), "bob-mobile");
}

TEST_CASE(numbers_survive_save_and_load_and_the_older_form_loads) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  phone.addContact("bob");
  std::vector<ContactNumber> list(1);
  list[0].label = "home";
  list[0].number = "bob-home";
  CHECK(phone.setContactNumbers("bob", list));
  StringPrint out;
  CHECK(phone.saveContacts(out));

  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.loadContacts(out.text));
  std::vector<PhoneContact> rows = restarted.contactList();
  CHECK(rows.size() == 1);
  if (rows.size() != 1) return;
  std::vector<ContactNumber> numbers = rows[0].numbers();
  CHECK(numbers.size() == 1);
  if (numbers.size() == 1) {
    CHECK_STR(numbers[0].label.c_str(), "home");
    CHECK_STR(numbers[0].number.c_str(), "bob-home");
  }

  Telephone app3(microphone, speaker);
  TelephoneGUI<RGB565> older(app3);
  const char* names = "{\"contacts\":[{\"name\":\"carol\"}]}";
  CHECK(older.loadContacts(names, strlen(names)));
  rows = older.contactList();
  CHECK(rows.size() == 1);
  if (rows.size() == 1) CHECK_STR(rows[0].dialTarget().c_str(), "carol");
}

TEST_CASE(contact_numbers_are_limited_and_need_a_manual_row) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  phone.addContact("bob");
  std::vector<ContactNumber> five(kMaxContactNumbers + 1);
  CHECK(!phone.setContactNumbers("bob", five));
  CHECK(!phone.setContactNumbers("nobody", std::vector<ContactNumber>()));
}

TEST_CASE(a_contact_with_several_numbers_is_not_dialed_by_a_tap) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  phone.addContact("bob");
  std::vector<ContactNumber> list(2);
  list[0].label = "mobile";
  list[0].number = "bob-mobile";
  list[1].label = "work";
  list[1].number = "bob-work";
  CHECK(phone.setContactNumbers("bob", list));
  phone.tapContact(0);  // no screen: the chooser cannot open, and nothing is dialed
  CHECK(phone.number().empty());
}

TEST_CASE(settings_survive_save_and_load) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(phone.loadConfig("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"192.168.1.10\"}", strlen("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"192.168.1.10\"}")));
  CHECK(phone.config().user == "alice");
  CHECK(phone.config().password == "secret");
  CHECK(phone.config().server == "192.168.1.10");
  CHECK(phone.config().isComplete());

  StringPrint out;
  CHECK(phone.saveConfig(out));

  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.config().user.empty());
  CHECK(restarted.loadConfig(out.text));
  CHECK(restarted.config().user == "alice");
  CHECK(restarted.config().password == "secret");
  CHECK(restarted.config().server == "192.168.1.10");
}

// The number for direct calls is stored with the settings (and a file without it still loads)
TEST_CASE(direct_call_number_is_stored_with_the_settings) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  const char* json = "{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\",\"number\":\"301\","
                     "\"ringtone\":2,\"ringVolume\":75}";
  CHECK(phone.loadConfig(json, strlen(json)));
  CHECK(phone.config().number == "301");
  CHECK(phone.config().ringtone == 2);
  CHECK(app.ringtone() == 2);  // the telephone rings with it
  CHECK(app.ringVolume() == 75);
  StringPrint out;
  CHECK(phone.saveConfig(out));
  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.loadConfig(out.text));
  CHECK(restarted.config().number == "301");
  CHECK(restarted.config().ringtone == 2);
  CHECK(restarted.config().ringVolume == 75);
  CHECK(!restarted.config().contactsOnly);  // not in the file: everyone may call
}

TEST_CASE(calls_from_contacts_only_is_stored_with_the_settings) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  const char* json = "{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\",\"contactsOnly\":true}";
  CHECK(phone.loadConfig(json, strlen(json)));
  CHECK(phone.config().contactsOnly);
  StringPrint out;
  CHECK(phone.saveConfig(out));
  CHECK(out.text.indexOf("\"contactsOnly\":true") >= 0);
  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.loadConfig(out.text));
  CHECK(restarted.config().contactsOnly);
}

// A file of an older version has no ringtone: the classic one at half volume
TEST_CASE(settings_without_a_ringtone_use_the_classic_one) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  const char* json = "{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}";
  CHECK(phone.loadConfig(json, strlen(json)));
  CHECK(phone.config().ringtone == 0);
  CHECK(phone.config().ringVolume == 50);
  CHECK_STR(String(Telephone::ringtoneName(0)), String("Classic"));
  CHECK(Telephone::ringtoneCount() == 3);
}

TEST_CASE(loading_settings_shows_the_configuration) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(phone.loadConfig("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}", strlen("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}")));
  CHECK(phone.config().isComplete());
}

TEST_CASE(malformed_settings_document_is_refused_and_keeps_the_settings) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(phone.loadConfig("{\"user\":\"alice\",\"password\":\"secret\"}", strlen("{\"user\":\"alice\",\"password\":\"secret\"}")));
  CHECK(!phone.loadConfig("{\"user\":", strlen("{\"user\":")));
  CHECK(phone.config().user == "alice");
  CHECK(phone.config().password == "secret");
}

TEST_CASE(own_number_is_listed_from_the_server_but_not_added_by_hand) {
  ContactList list("alice", kTelephoneMaxContacts);
  std::vector<DirectoryUser> users(1);
  users[0].name = "alice";
  users[0].number = "101";
  CHECK(list.setDirectory(users));
  CHECK(list.rows().size() == 1);
  CHECK(list.rows()[0].name == "alice" && list.rows()[0].number() == "101");
  CHECK(!list.add("alice", kSourceManual));
  CHECK(!list.canAdd("alice"));
}

TEST_CASE(external_number_is_defined_saved_and_dialed) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  CHECK(phone.addContact("office"));
  ContactNumber line;
  line.label = "office";
  line.number = "+4930111999";  // not a user: the server sends the call to its trunk
  CHECK(phone.setContactNumbers("office", std::vector<ContactNumber>{line}));

  std::vector<PhoneContact> rows = phone.contactList();
  size_t index = rows.size();
  for (size_t i = 0; i < rows.size(); i++) {
    if (rows[i].name == "office") index = i;
  }
  CHECK(index < rows.size());
  phone.tapContact(index);  // one number: dialed at once
  CHECK(phone.number() == "+4930111999");

  StringPrint out;
  CHECK(phone.saveContacts(out));
  Telephone app2(microphone, speaker);
  TelephoneGUI<RGB565> restarted(app2);
  CHECK(restarted.loadContacts(out.text));
  CHECK(restarted.contactList().size() == 1);
  CHECK(restarted.contactList()[0].dialTarget() == "+4930111999");
}

TEST_CASE(own_name_from_the_settings_is_listed_before_the_directory) {
  ContactList list("alice", kTelephoneMaxContacts);
  list.setOwn("alice");
  CHECK(list.rows().size() == 1);
  CHECK(list.rows()[0].name == "alice" && list.rows()[0].sources == kSourceOwn);
  CHECK(sourceNames(list.rows()[0].sources) == "Own");
  CHECK(!list.add("alice", kSourceManual));

  // the server's directory adds the number to the same row
  std::vector<DirectoryUser> users(1);
  users[0].name = "alice";
  users[0].number = "101";
  CHECK(list.setDirectory(users));
  CHECK(list.rows().size() == 1 && list.rows()[0].number() == "101");
  CHECK(list.rows()[0].sources == (kSourceOwn | kSourceServer));

  // a new name: the own row moves, the old name is gone
  list.setOwn("carol");  // alice stays a server user; carol is the own row
  CHECK(list.rows().size() == 2);
  CHECK(list.rows()[0].name == "alice" && list.rows()[0].sources == kSourceServer);
  CHECK(list.rows()[1].name == "carol" && list.rows()[1].sources == kSourceOwn);
  list.setOwn("alice");  // carol has no source left and is removed
  CHECK(list.rows().size() == 1);
  CHECK(list.rows()[0].sources == (kSourceOwn | kSourceServer));
}

TEST_CASE(manual_contacts_can_be_added_in_server_mode) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);  // contacts are not editable: a server with a directory
  CHECK(!phone.isContactEditable());
  CHECK(phone.addContact("dora"));
  CHECK(phone.contactList().size() == 1);
  CHECK(phone.contactList()[0].has(kSourceManual));
}

TEST_CASE(server_row_takes_manual_numbers_but_keeps_its_name_and_extension) {
  ContactList list("me", kTelephoneMaxContacts);
  std::vector<DirectoryUser> users(1);
  users[0].name = "alice";
  users[0].number = "101";
  CHECK(list.setDirectory(users));
  CHECK(list.rows()[0].sources == kSourceServer);

  ContactNumber mobile;
  mobile.label = "mobile";
  mobile.number = "+4917012345";
  CHECK(list.setManualNumbers("alice", std::vector<ContactNumber>{mobile}));
  CHECK(list.rows()[0].name == "alice" && list.rows()[0].number() == "101");  // server fields unchanged
  CHECK(list.rows()[0].sources == (kSourceServer | kSourceManual));
  CHECK(list.rows()[0].numbers().size() == 2);  // the extension and the mobile

  CHECK(!list.setManualNumbers("alice", std::vector<ContactNumber>{mobile}));  // same: no change
  CHECK(list.setManualNumbers("alice", std::vector<ContactNumber>()));          // back to the server only
  CHECK(list.rows()[0].sources == kSourceServer);
  CHECK(!list.setManualNumbers("alice", std::vector<ContactNumber>()));
}

TEST_CASE(telephone_numbers_are_dialed_without_spaces_and_brackets) {
  CHECK(dialForm("+49 (30) 12-34") == "+49301234");
  CHECK(dialForm("030 1234") == "0301234");
  CHECK(dialForm("bob-mobile") == "bob-mobile");     // a user name keeps its hyphen
  CHECK(dialForm("bob@10.0.0.7:5070") == "bob@10.0.0.7:5070");
}

TEST_CASE(own_numbers_survive_save_and_load) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(phone.loadConfig("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}",
                         strlen("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}")));
  const char* doc = "{\"contacts\":[{\"name\":\"alice\",\"numbers\":[{\"label\":\"Mobile\",\"number\":\"+49 170 1\"}]}]}";
  CHECK(phone.loadContacts(doc, strlen(doc)));
  std::vector<PhoneContact> rows = phone.contactList();
  CHECK(rows.size() == 1 && rows[0].name == "alice");
  CHECK(rows.size() == 1 && rows[0].has(kSourceOwn) && rows[0].has(kSourceManual));
  CHECK(rows.size() == 1 && rows[0].manual.size() == 1 && rows[0].manual[0].number == "+49 170 1");

  StringPrint out;
  CHECK(phone.saveContacts(out));
  CHECK(strstr(out.text.c_str(), "+49 170 1") != nullptr);
}

TEST_CASE(tapping_own_number_dials_only_alternatives) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  CHECK(phone.loadConfig("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}",
                         strlen("{\"user\":\"alice\",\"password\":\"secret\",\"server\":\"\"}")));
  phone.tapContact(0);  // the own row alone: nothing is dialed
  CHECK(phone.number().empty());

  const char* one = "{\"contacts\":[{\"name\":\"alice\",\"numbers\":[{\"label\":\"Mobile\",\"number\":\"+4917099\"}]}]}";
  CHECK(phone.loadContacts(one, strlen(one)));
  phone.tapContact(0);  // one alternative number: dialed at once
  CHECK(phone.number() == "+4917099");
}

// ---- the Messages page (MessagesPage): the conversations, without a screen

// A conversation is the other side's name: the address with and without the server's part are one
// conversation, and the answer goes to the address of the last message
TEST_CASE(messages_are_grouped_by_the_name_of_the_other_side) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  page.received("bob@192.168.1.23:5062", "hi");
  page.received("Bob", "through the server");
  page.received("carol@192.168.1.31:5062", "hello");
  const auto& list = page.conversations();
  CHECK(list.size() == 2);
  if (list.size() != 2) return;
  CHECK(list[0].name == "bob");
  CHECK(list[0].address == "Bob");  // the answer goes where the last one came from
  CHECK(list[0].preview == "through the server");
  CHECK(!list[0].lastOutgoing);
  CHECK(list[1].name == "carol");
  CHECK(page.unread() == 3);
  CHECK(page.openMessages().empty());  // only the open conversation is in RAM
  page.open(1);                        // bob: carol wrote last
  CHECK(page.openMessages().size() == 2);
  CHECK(page.unread() == 1);
  page.showList();
  CHECK(page.openMessages().empty());
}

// Opening a conversation reads it; the list has the latest conversation on top
TEST_CASE(opening_a_conversation_marks_it_read) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  page.received("bob@192.168.1.23:5062", "one");
  page.received("carol@192.168.1.31:5062", "two");
  page.received("carol@192.168.1.31:5062", "three");
  CHECK(!page.isConversationOpen());
  page.open(0);  // the top row: carol, who wrote last
  CHECK(page.isConversationOpen());
  CHECK(page.openMessages().size() == 2);
  CHECK(page.unread() == 1);  // bob's is still unread
  page.showList();
  CHECK(!page.isConversationOpen());
  page.open(1);
  CHECK(page.unread() == 0);
  page.open(5);  // no such row: nothing changes
  CHECK(page.isConversationOpen());
}

// A message the client does not take (here: it is not started) is kept as Not sent; an empty text is
// not sent at all
TEST_CASE(a_message_that_cannot_be_sent_is_listed_as_not_sent) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  page.writeTo("bob@192.168.1.23:5062");
  page.setText("   ");
  CHECK(!page.send());
  CHECK(page.conversations().size() == 1 && page.openMessages().empty());
  page.setText("are you there?");
  CHECK(!page.send());
  const auto& open = page.openMessages();
  CHECK(open.size() == 1);
  if (open.size() != 1) return;
  CHECK(open[0].outgoing);
  CHECK(open[0].code == -1);
  CHECK(page.conversations()[0].lastOutgoing);
  CHECK(page.unread() == 0);
  page.showList();
  page.writeTo("dave");  // a new conversation without a message is not kept
  page.showList();
  CHECK(page.conversations().size() == 1);
}

// The page keeps the last kMaxMessages of each conversation and the last kMaxConversations conversations
TEST_CASE(messages_page_keeps_the_latest_messages_and_conversations) {
  using Page = MessagesPage<RGB565>;
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  for (size_t i = 0; i < Page::kMaxMessages + 5; i++) page.received("bob", "text " + std::to_string(i));
  CHECK(page.conversations().size() == 1);
  page.open(0);
  CHECK(page.openMessages().size() == Page::kMaxMessages);
  CHECK(page.openMessages().size() && page.openMessages()[0].text == "text 5");  // the oldest went
  page.showList();
  for (size_t i = 0; i < Page::kMaxConversations; i++) page.received("user" + std::to_string(i), "hi");
  CHECK(page.conversations().size() == Page::kMaxConversations);
  bool bob = false;
  for (const auto& c : page.conversations()) bob = bob || c.name == "bob";
  CHECK(!bob);  // bob's was the oldest conversation
}

// With a file the messages survive a restart of the phone: the list comes back from the file, and a
// conversation is read from it when it is opened
TEST_CASE(messages_are_kept_in_their_file) {
  char dir[] = "/tmp/tinysip-historyXXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  SDMMCFS fs;
  fs.setRoot(dir);
  {
    SipFileMessageHistory<SDMMCFS> file(fs, "/messages.json", 30, 10);
    CHECK(file.begin());
    Telephone app(microphone, speaker);
    TelephoneGUI<RGB565> phone(app);
    auto& page = phone.messagesPage();
    page.setHistory(file);
    page.received("bob@192.168.1.23:5062", "Lunch at 12? \"The\" new place");
    page.received("carol@192.168.1.31:5062", "hello");
    SipChatMessage sending;  // a message that was still waiting for its answer
    sending.peer = "carol";
    sending.address = "carol@192.168.1.31:5062";
    sending.outgoing = true;
    sending.text = "are you there?";
    CHECK(file.add(sending) != 0);
  }
  SipFileMessageHistory<SDMMCFS> file(fs, "/messages.json", 30, 10);
  CHECK(file.begin());
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  page.setHistory(file);
  const auto& list = page.conversations();
  CHECK(list.size() == 2);
  if (list.size() == 2) {
    CHECK(list[0].name == "bob");
    CHECK(list[0].address == "bob@192.168.1.23:5062");
    CHECK(list[1].preview == "are you there?" && list[1].lastOutgoing);
  }
  page.open(0);  // carol: the latest
  CHECK(page.openMessages().size() == 2);
  if (page.openMessages().size() == 2) CHECK(page.openMessages()[1].code == -1);  // the answer cannot come now
  page.open(1);
  CHECK(page.openMessages().size() == 1 && page.openMessages()[0].text == "Lunch at 12? \"The\" new place");
  fs.remove("/messages.json");
  rmdir(dir);
}


// The unread marks and the times of the messages survive a restart: the list shows the badge and how
// long ago the last message came; opening the conversation clears the mark in the file too
static uint32_t testClock() { return 1765180800; }  // 2025-12-08
TEST_CASE(unread_messages_and_times_survive_a_restart) {
  char dir[] = "/tmp/tinysip-unreadXXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  SDMMCFS fs;
  fs.setRoot(dir);
  SipMessageHistory::setClock(testClock);
  {
    SipFileMessageHistory<SDMMCFS> file(fs, "/messages.json", 30, 10);
    CHECK(file.begin());
    Telephone app(microphone, speaker);
    TelephoneGUI<RGB565> phone(app);
    auto& page = phone.messagesPage();
    page.setHistory(file);
    page.received("bob@192.168.1.23:5062", "one");
    page.received("bob@192.168.1.23:5062", "two");
    page.received("carol@192.168.1.31:5062", "hello");
    CHECK(page.unread() == 3);
  }
  {
    SipFileMessageHistory<SDMMCFS> file(fs, "/messages.json", 30, 10);
    CHECK(file.begin());
    const auto unread = file.unreadByPeer();
    CHECK(unread.size() == 2);
    Telephone app(microphone, speaker);
    TelephoneGUI<RGB565> phone(app);
    auto& page = phone.messagesPage();
    page.setHistory(file);
    CHECK(page.unread() == 3);
    const auto& list = page.conversations();
    CHECK(list.size() == 2);
    if (list.size() == 2) {
      CHECK(list[0].name == "bob" && list[0].unread == 2);
      CHECK(list[0].lastTime == testClock());
    }
    page.open(1);  // bob (carol is the latest)
    CHECK(page.unread() == 1);
  }
  SipFileMessageHistory<SDMMCFS> file(fs, "/messages.json", 30, 10);
  CHECK(file.begin());
  const auto unread = file.unreadByPeer();
  CHECK(unread.size() == 1 && unread[0].first == "carol" && unread[0].second == 1);
  bool timed = true;
  file.forEach([&](const SipChatMessage& m) {
    timed = timed && m.time == testClock();
    return true;
  });
  CHECK(timed);
  SipMessageHistory::setClock(nullptr);
  fs.remove("/messages.json");
  rmdir(dir);
}

// The contacts icon of a new message lists the contacts; a tap puts the name into To, and the message
// (several lines) goes to that contact
TEST_CASE(a_new_message_takes_its_address_from_the_contacts) {
  Telephone app(microphone, speaker);
  TelephoneGUI<RGB565> phone(app);
  phone.setContactsEditable(true);
  CHECK(phone.addContact("bob"));
  CHECK(phone.addContact("carol"));
  auto& page = phone.messagesPage();
  page.showContactPicker();  // only for a new message
  CHECK(!page.isContactPickerShown());
  page.compose();
  page.showContactPicker();
  CHECK(page.isContactPickerShown());
  CHECK(page.pickerNames().size() == 2);
  if (page.pickerNames().size() != 2) return;
  CHECK(page.pickerNames()[1] == "carol");
  page.pickContact(1);
  CHECK(!page.isContactPickerShown());
  CHECK(page.toText() == "carol");
  page.setText("first line\nsecond line");
  page.send();  // the client is not started: listed as not sent
  const auto& list = page.conversations();
  CHECK(list.size() == 1);
  if (list.size() == 1) {
    CHECK(list[0].name == "carol");
    CHECK(list[0].preview == "first line second line");  // one line in the list
  }
  CHECK(page.openMessages().size() == 1 && page.openMessages()[0].text == "first line\nsecond line");
}

// A message that comes in while another page is shown: a notification with the sender and the start of
// the text; Open shows the conversation. On the Messages page there is none.
TEST_CASE(a_new_message_on_another_page_is_notified) {
  Telephone app(microphone, speaker);
  app.setMessagesActive(true);
  TelephoneGUI<RGB565> phone(app);
  auto& page = phone.messagesPage();
  page.view.visible = true;  // the Messages page is shown
  phone.messageReceived("bob@192.168.1.23:5062", "hi");
  CHECK(!phone.isNotificationShown());
  page.view.visible = false;  // another page
  phone.messageReceived("carol@192.168.1.31:5062", "Lunch at 12?\nThe new place");
  CHECK(phone.isNotificationShown());
  CHECK(phone.notification() == "carol: Lunch at 12?...");
  phone.openNotification();
  CHECK(!phone.isNotificationShown());
  CHECK(page.isConversationOpen("carol"));
  CHECK(page.unread() == 1);  // bob's
}
