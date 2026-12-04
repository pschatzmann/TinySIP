#pragma once
// Arduino sketches only see the top level of src/, so the telephone application is also
// available as <Telephone.h>. It needs TinyMaterialDesign, TinyFonts and arduino-audio-tools.
#include "tinysip/client/Telephone.h"

// Unless NO_TINYSIP_NAMESPACE is defined, the names of the library are visible without the
// tinysip:: prefix (define it to keep the prefix, e.g. when a name clashes)
#ifndef NO_TINYSIP_NAMESPACE
using namespace tinysip;
#endif
