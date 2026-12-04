#pragma once
// GUI umbrella header for TinySIP.
// Usage:
//   #include <TinySIP.h>
//   #include <TinySIP/gui/GUI.h>

#include <TinyJSON.h>
#include <TinyGPU.h>
#include "TinySIP/gui/client/TelephoneGUI.h"
#include "TinySIP/gui/server/SipServerGUI.h"

namespace tinysip {}

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
