// Desktop check of the GUI examples. It includes the sketch unchanged, runs it
// the way the emulator does (setup() and loop()), optionally dials CALL_TARGET
// once registered, and saves the screen to SCREENSHOT_FILE after SCREENSHOT_MS.
// The sketches have no test code of their own.
//
// Define GUI_TELEPHONE (TelephoneGUI.ino) or GUI_SERVER (SipServerGUI.ino).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(GUI_TELEPHONE)
#include "../examples/TelephoneGUI/TelephoneGUI.ino"
// the telephone's objects under the names the hooks below use
TelephoneGUI<RGB565>& phone = gui;
SipClient& client = telephone.client();
#elif defined(GUI_SERVER)
#include "../examples/SipServerGUI/SipServerGUI.ino"
#else
#error "define GUI_TELEPHONE or GUI_SERVER"
#endif

#ifndef CALL_TARGET
#define CALL_TARGET ""
#endif

#if defined(GUI_TELEPHONE)
// The page and the dialog of the picture (chosen by the target's defines). Opened in setup(), and again
// when the search for a server has ended (it ends with the phone page).
void showTargetPage() {
#if defined(SHOW_LOG)
  phone.showLog();
#endif
#if defined(SHOW_SETTINGS)
  phone.showSettingsPage();  // the applied configuration is in the fields
#endif
#if defined(SHOW_CONTACTS) || defined(CONTACTS_EDITABLE)
  phone.showContacts();  // with a server: its users (the list arrives after registration)
#endif
#if defined(CONTACTS_EDIT)
  phone.setContactsEditing(true);  // Edit icons next to each address
#endif
#if defined(CONTACTS_MENU)
  phone.showContactMenu();
#endif
#if defined(CONTACTS_ADD)
  phone.showAddContact();
#endif
#if defined(CONTACTS_RENAME)
  phone.showEditContact(1);  // the Edit dialog of carol: its sources are shown under the field
#endif
#if defined(CONTACTS_DELETE)
  phone.setContactsEditing(true);
  phone.showDeleteContact(1);
#endif
#if defined(CONTACTS_NUMBERS)
  phone.showNumberChooser("bob");  // a tap on bob lists the numbers to call
#endif
#if defined(CALL_INCOMING)
  phone.showIncomingCall("bob");  // the incoming-call popup, over the phone page
#endif
}
#endif
// The account the telephone screenshot registers with (entered on the settings page
// in a real device). Define SHOW_CONFIG to keep the settings page on the screen.
#ifndef USER
#define USER "alice"
#endif
#ifndef PASSWORD
#define PASSWORD "alice-secret"
#endif

namespace {

// A Print that writes the screenshot to a BMP file
class FileOutput : public Print {
 public:
  explicit FileOutput(const char* name) : file_(fopen(name, "wb")) {}
  ~FileOutput() {
    if (file_) fclose(file_);
  }
  size_t write(uint8_t b) override { return file_ ? fwrite(&b, 1, 1, file_) : 0; }
  size_t write(const uint8_t* buf, size_t n) override { return file_ ? fwrite(buf, 1, n, file_) : 0; }

 private:
  FILE* file_;
};

}  // namespace

#if defined(GUI_SERVER)
// USERS=n: n accounts that register from this process with raw REGISTER requests
// (to check the list of registered users with many users). Digest auth is off for it.
void registerUsers(int n) {
  static WiFiUDP regUdp;
  regUdp.begin(6000);
  server.setAuthRequired(false);
  for (int i = 0; i < n; i++) {
    char user[16];
    snprintf(user, sizeof(user), "user%02d", i);
    server.addUser(user, "secret");
    char msg[512];
    snprintf(msg, sizeof(msg),
             "REGISTER sip:192.168.1.39 SIP/2.0\r\n"
             "Via: SIP/2.0/UDP 127.0.0.1:6000;branch=z9hG4bKreg%d\r\n"
             "From: <sip:%s@192.168.1.39>;tag=t%d\r\n"
             "To: <sip:%s@192.168.1.39>\r\n"
             "Call-ID: reg%d@test\r\n"
             "CSeq: 1 REGISTER\r\n"
             "Contact: <sip:%s@127.0.0.1:6000>\r\n"
             "Expires: 3600\r\n"
             "Content-Length: 0\r\n\r\n",
             i, user, i, user, i, user);
    regUdp.beginPacket(IPAddress(127, 0, 0, 1), 5060);
    regUdp.write(reinterpret_cast<const uint8_t*>(msg), strlen(msg));
    regUdp.endPacket();
  }
}
#endif

int main() {
  // the SDL window goes to the upper left corner of the screen (SDL_VIDEO_WINDOW_POS, unless set already)
  setenv("SDL_VIDEO_WINDOW_POS", "0,0", 0);
#if defined(GUI_TELEPHONE)
  // TEL_NO_PHONE=1: messages only; TEL_NO_MESSAGES=1: calls only (the sketch's switches, read by setup())
  if (getenv("TEL_NO_PHONE")) TELEPHONE_ACTIVE = false;
  if (getenv("TEL_NO_MESSAGES")) MESSAGES_ACTIVE = false;
#endif
  setup();
#if defined(GUI_SERVER)
  // USERS=n registers n users first; SERVER_PAGE=0..3 selects the page
  if (const char* users = getenv("USERS")) registerUsers(atoi(users));
  // TRUNK=ip:port (TRUNK_USER, TRUNK_PASSWORD, TRUNK_NUMBER): the provider the server forwards to
  if (const char* trunk = getenv("TRUNK")) {
    String host(trunk);
    const int colon = host.indexOf(':');
    IPAddress ip;
    ip.fromString(host.substring(0, colon).c_str());
    const uint16_t port = static_cast<uint16_t>(host.substring(colon + 1).toInt());
    const char* user = getenv("TRUNK_USER") ? getenv("TRUNK_USER") : "";
    const char* password = getenv("TRUNK_PASSWORD") ? getenv("TRUNK_PASSWORD") : "";
    server.setTrunk(ip, port, user, password);
    server.setTrunkNumber(getenv("TRUNK_NUMBER") ? getenv("TRUNK_NUMBER") : "");
  }
  if (const char* page = getenv("SERVER_PAGE")) gui.showPage(atoi(page));
  if (getenv("MENU")) gui.showMenu();
  if (getenv("SHUTDOWN")) gui.showShutdown();
  if (const char* field = getenv("EDIT_FIELD")) gui.editTrunkField(atoi(field));
  // RECORDING=file: the recording of the auto reply (WAV, MP3 or AAC), as the Choose file dialog loads it
  if (const char* file = getenv("RECORDING")) gui.loadRecording(file);
#endif
#if defined(GUI_TELEPHONE) && defined(PREFILL_PASSWORD)
  // no user yet, so the settings page stays open with the password masked
  PhoneConfig cfg;
  cfg.password = PREFILL_PASSWORD;
  phone.applyConfig(cfg);
#elif defined(GUI_TELEPHONE) && !defined(SHOW_CONFIG)
  PhoneConfig cfg;
  cfg.user = USER;
  cfg.password = PASSWORD;
  phone.applyConfig(cfg);  // the same path as Save on the settings page
#endif
#if defined(GUI_TELEPHONE) && defined(CONTACTS_EDITABLE)
  // the server has no user directory: the phone keeps its own contacts
  phone.setContactsEditable(true);
  phone.addContact("bob");
  phone.addContact("carol");
#endif
#if defined(GUI_TELEPHONE) && defined(CONTACTS_NUMBERS)
  {
    // bob has a mobile and a work number: the list shows them, the Edit button changes them
    std::vector<ContactNumber> numbers(2);
    numbers[0].label = "mobile";
    numbers[0].number = "bob-mobile";
    numbers[1].label = "work";
    numbers[1].number = "bob-work";
    phone.setContactNumbers("bob", numbers);
  }
#endif
#if defined(GUI_TELEPHONE)
  showTargetPage();
#endif
#if defined(GUI_TELEPHONE) && defined(TINYSIP_SCREEN_TEST)
  // the pages and the dialogs, chosen in the environment: TEL_PAGE (0 phone, 1 contacts, 2 settings,
  // 3 log, 4 messages), TEL_HOOK (incoming, choose, edit, editing, menu, add, delete, messages, conversation,
  // compose, picker, notify)
  if (const char* page = getenv("TEL_PAGE")) phone.openPage(atoi(page));
  if (const char* hook = getenv("TEL_HOOK")) {
    std::vector<ContactNumber> numbers(2);  // bob's numbers, for the numbers and choose hooks
    numbers[0].label = "mobile";
    numbers[0].number = "bob-mobile";
    numbers[1].label = "work";
    numbers[1].number = "bob-work";
    phone.setContactNumbers("bob", numbers);
    if (!strcmp(hook, "incoming")) phone.showIncomingCall("bob");
    if (!strcmp(hook, "choose")) phone.showNumberChooser("bob");
    if (!strcmp(hook, "edit")) phone.showEditContact(1);
    if (!strcmp(hook, "edit_own")) phone.showEditContact(0);  // the own row: its sources as icons
    if (!strcmp(hook, "editing")) phone.setContactsEditing(true);  // the Edit icons of the list
    if (!strcmp(hook, "menu")) phone.showContactMenu();
    if (!strcmp(hook, "menuserver")) {  // a server with a user directory: no contacts of the phone
      phone.setContactsEditable(false);
      phone.showContactMenu();
    }
    if (!strcmp(hook, "add")) phone.showAddContact();
    if (!strcmp(hook, "delete")) phone.showDeleteContact(1);
    // "messages", "conversation": filled in the loop below, once the SIP client runs
  }
#endif
  // SCREENSHOT_MS in the environment overrides the compiled value (a long run keeps the GUI open)
  uint32_t duration = SCREENSHOT_MS;
  if (const char* ms = getenv("SCREENSHOT_MS")) duration = static_cast<uint32_t>(atol(ms));
  const uint32_t start = millis();
  bool dialed = false;
  while (millis() - start < duration) {
    loop();
#if defined(GUI_TELEPHONE)
    if (!dialed && String(CALL_TARGET).length() && client.isRegistered() &&
        client.callState() == SipCallState::Idle) {
      dialed = true;
      phone.setNumber(CALL_TARGET);
      client.call(CALL_TARGET);
    }
#endif
#if defined(GUI_TELEPHONE) && !defined(TINYSIP_SCREEN_TEST)
    // the search for a server ends with the phone page: the page of the picture is opened again
    static bool reopened = false;
    if (!reopened && !phone.isWaitingForServer() && millis() - start > duration / 2) {
      reopened = true;
      showTargetPage();
    }
#endif
#if defined(GUI_TELEPHONE) && defined(TINYSIP_SCREEN_TEST)
    // the search for a server ends with the phone page: the page of TEL_PAGE / TEL_HOOK is opened again
    static bool shownAgain = false;
    if (!shownAgain && !phone.isWaitingForServer() && millis() - start > duration / 2) {
      shownAgain = true;
      const char* hook = getenv("TEL_HOOK");
      if (hook && (!strcmp(hook, "messages") || !strcmp(hook, "conversation"))) {
        // "messages": the list of conversations; "conversation": the one with bob. The phones of the
        // picture are not on the network: the answers to the sent messages are given here
        auto& messages = phone.messagesPage();
        messages.received("carol@192.168.1.31:5062", "Call me when you are back");
        messages.received("bob@192.168.1.23:5062", "Lunch at 12? The new place next to the station.");
        phone.openPage(4);
        messages.writeTo("bob@192.168.1.23:5062");
        messages.setText("Yes, see you there");
        messages.send();
        messages.result("bob@192.168.1.23:5062", 200);
        messages.received("bob@192.168.1.23:5062", "Great, I will book a table");
        messages.setText("Thanks!");
        messages.send();
        messages.received("dave@192.168.1.40:5062", "The parcel is here");
        if (!strcmp(hook, "messages")) messages.showList();
      } else if (hook && (!strcmp(hook, "compose") || !strcmp(hook, "picker"))) {
        // a new message: "compose" with a text of two lines, "picker" with the list of the contacts icon
        auto& messages = phone.messagesPage();
        phone.openPage(4);
        messages.compose();
        if (!strcmp(hook, "compose")) {
          messages.setText("Are you coming tonight?\nThe train is late");
        } else {
          messages.showContactPicker();
        }
      } else if (hook && !strcmp(hook, "notify")) {  // a message comes in while the phone page is shown
        phone.openPage(0);
        phone.messageReceived("carol@192.168.1.31:5062", "Call me when you are back");
      } else if (const char* page = getenv("TEL_PAGE")) {
        phone.openPage(atoi(page));
      }
    }
#endif
    delay(1);
  }
  FileOutput out(SCREENSHOT_FILE);
  app.saveScreenshot(out);
  return 0;
}
