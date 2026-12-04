#pragma once
// TinySIP - header only SIP client and server for Arduino (and the desktop via
// Arduino-Emulator). Include this file only.
//
//   #include <TinySIP.h>
//   SipServer server;   // registrar + proxy
//   SipClient client;   // user agent: register, call, answer, hang up

#include "tinysip/SipConfig.h"
#include "tinysip/SipUtil.h"
#include "tinysip/SipMD5.h"
#include "tinysip/SipUri.h"
#include "tinysip/SipMessage.h"
#include "tinysip/SipDigest.h"
#include "tinysip/SipSdp.h"
#include "tinysip/SipRtp.h"
#include "tinysip/SipTransport.h"
#include "tinysip/SipTransaction.h"
#include "tinysip/SipDialog.h"
#include "tinysip/client/SipClient.h"
#include "tinysip/client/SipPhones.h"
#include "tinysip/client/SipContacts.h"
#include "tinysip/server/SipServer.h"

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
