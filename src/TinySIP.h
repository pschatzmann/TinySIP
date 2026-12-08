#pragma once
// TinySIP - header only SIP client and server for Arduino (and the desktop via
// Arduino-Emulator). Include this file only.
//
//   #include <TinySIP.h>
//   SipServer server;   // registrar + proxy
//   SipClient client;   // user agent: register, call, answer, hang up

#include "TinySIP/SipConfig.h"
#include <TinyJSON.h>
#include "TinySIP/SipUtil.h"
#include "TinySIP/SipClock.h"
#include "TinySIP/SipMD5.h"
#include "TinySIP/SipUri.h"
#include "TinySIP/SipMessage.h"
#include "TinySIP/SipDigest.h"
#include "TinySIP/SipSdp.h"
#include "TinySIP/SipRtp.h"
#include "TinySIP/SipTransport.h"
#include "TinySIP/SipTransaction.h"
#include "TinySIP/SipDialog.h"
#include "TinySIP/client/SipClient.h"
#include "TinySIP/client/SipPhones.h"
#include "TinySIP/client/SipContacts.h"
#include "TinySIP/server/SipServer.h"
#include "TinySIP/server/SipServerFiles.h"

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
