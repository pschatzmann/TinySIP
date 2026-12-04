#pragma once
// Arduino sketches only see the top level of src/, so the GUI header is also
// available as <SipServerGUI.h>. It needs TinyMaterialDesign (see the header).
#include "tinysip/guiserver/SipServerGUI.h"

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
