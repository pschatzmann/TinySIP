#pragma once
// The theme of the TinySIP screens (the phone and the server GUI): the Lato fonts of TinyFonts with
// TinyMaterialDesign's dark theme. A sketch takes it as the theme of its App:
//   App<RGB565> app(board, tinysip::guiTheme<RGB565>());
// Needs TinyMaterialDesign and TinyFonts.

#include <TinyMaterialDesign.h>
#include <TinyFontsGPU.h>  // TinyFonts: the Lato fonts of the screen
#include <TinyFonts/Fonts/Lato10.h>

namespace tinysip {

/// The dark theme with the Lato fonts of TinyFonts for the labels, body text, titles and the large
/// values. The fonts are kept by the function, so the theme can be copied.
template <typename RGB_T = TINYMD_DEFAULT_RGB_T>
MaterialTheme<RGB_T> guiTheme() {
  static tinyfonts::TinyGPUFont<RGB_T> labelFont(tinyfonts::Lato10);
  static tinyfonts::TinyGPUFont<RGB_T> bodyFont(tinyfonts::Lato12);
  static tinyfonts::TinyGPUFont<RGB_T> titleFont(tinyfonts::Lato16);
  static tinyfonts::TinyGPUFont<RGB_T> headlineFont(tinyfonts::Lato32);
  MaterialTheme<RGB_T> theme = defaultDarkTheme<RGB_T>();
  theme.typography.label = &labelFont;
  theme.typography.body = &bodyFont;
  theme.typography.title = &titleFont;
  theme.typography.headline = &headlineFont;
  return theme;
}

}  // namespace tinysip
