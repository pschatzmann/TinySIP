#pragma once
// Arduino sketches only see the top level of src/, so the GUI headers are
// available as <TinySIPGUI.h>. It needs TinyMaterialDesign (see the headers).
#include "TinySIP/gui/client/TelephoneGUI.h"
#include "TinySIP/gui/server/SipServerGUI.h"

namespace tinysip {}

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
