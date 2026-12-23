#pragma once
// view/XmlInflater.h  --  XML UI (<AlphaUI> files) -> a View tree inside a Screen.
//
//   <Canvas alpha:renderMode="ScreenSpaceOverlay" alpha:width="match_parent" alpha:height="match_parent" alpha:orientation="vertical" alpha:padding="24dp" alpha:bgColor="#171923">
//       <TextView alpha:id="@+id/title" alpha:text="Hello" alpha:textSize="28sp" alpha:textColor="#FFFFFF" alpha:gravity="center" alpha:marginBottom="8dp"/>
//       <LinearLayout alpha:orientation="horizontal" alpha:padding="12dp" alpha:bgColor="#252A38" alpha:cornerRadius="16dp"> ... </LinearLayout>
//       <Button alpha:text="PLAY" alpha:bgColor="#547FE8" alpha:textColor="#FFFFFF" alpha:cornerRadius="12dp" alpha:height="56dp" alpha:onClick="onPlayClicked"/>
//   </Canvas>
//
//   Elements   Canvas (the screen itself: always a Screen Space - Overlay canvas; <AlphaUI> is accepted as the old name) · LinearLayout (orientation, default horizontal) · FrameLayout (free placement) · TextView · Button
//   Common     id width height margin marginTop/Bottom/Left/Right padding paddingTop/Bottom/Left/Right bgColor cornerRadius alpha visible ghostTouch weight layoutGravity
//              anchor (center top_left top_center top_right center_left center_right bottom_left bottom_center bottom_right) anchorX anchorY
//   Layouts    orientation vertical|horizontal|none · spacing · autoSize (shrink-wrap the children)
//   ProgressBar progress (0..1) trackColor fillColor fillColor2 animated
//   TextView   text textSize(sp) textColor gravity(left|center|right) wrap(default: true unless width is wrap_content) textStyle (bold/italic: parsed, not rendered:
//              the engine ships one font file)
//   Button     text bgColor textColor onClick   (pressed colour = the bgColor darkened)
//   Layout     spacing (dp) between children
//   Units      "24dp" "14sp" "8px" "5au" "match_parent" "wrap_content"; a bare number is dp. 1 dp = 2 AU (Alpha Units, see core/Dp.h).
//   Colours    #RGB #RRGGBB #AARRGGBB and a few names.     The attribute prefix ("alpha:") is optional.
//   Border     borderColor borderWidth(default 1dp when only the colour is given)   shadow (true|false; views have none unless asked)
//   Button     bgImage (an asset path: the button's picture, via Options::imageLoader)
//   Button     style="glass"|"accent" (the game's two button looks: Theme tokens glass/glassHi/text/stroke or accent->accentAlt) outline (glass border colour)
//   STYLE FILES  alpha:style="bgmi_slot.xml" on ANY view: the file assets/Styles/bgmi_slot.xml (the look: colours, gradient, corners, a vector picture)
//              <style>
//                <background color="#CC0E1621" cornerRadius="10au"/>        solid fill (a Button: its normal colour) + corner radius
//                <gradient type="linear" angle="90" startColor="#.." endColor="#.."/>   linear (0 = left->right, 90 = top->bottom) | radial
//                <stroke width="2au" color="#.."/>                           an outline (leave it out: no border)
//                <shadow color="#80000000" blur="12au" dx="0" dy="4au"/>     <pressed color="#.."/> (Button)   <text color="#.."/>
//                <padding all="8au"/> or left/top/right/bottom               <opacity value="0.9"/>
//                <vector width="140au" height="48au" viewportWidth="140" viewportHeight="48" quality="2">   a picture drawn behind the content
//                  <path pathData="M10,0 L140,0 L130,48 L0,48 Z" fillColor="#E60E1621" fillColor2="#E6162A3F" fillAngle="90"
//                        strokeColor="#FFB020" strokeWidth="2" fillType="evenOdd"/>       (M L H V C S Q T A Z, absolute and relative)
//                </vector>
//              </style>
//              Colours accept @color/tokens. The vector is rasterised once (anti-aliased, view/VectorRaster) and shared by every view that uses the file;
//              it is stretched to the view, so keep its proportions close to the views'. An explicit attribute on the view (bgColor, ...) wins over the style.
//              Scripts: Button.SetStyle("bgmi_slot_on.xml") (the old names "glass" / "accent" still work).
//   ImageView  src (an asset path, via Options::imageLoader) scaleType(fitCenter|centerCrop|fitXY|fitInside|center|topLeft) draggable
//   ScrollView orientation spacing padding (apply to its content layout); children are the scrolled content
//   Slider     min max value trackColor fillColor fillColor2 thumbColor
//   Switch     checked trackOn trackOff     Checkbox  text checked textColor     EditText  hint text
//   Joystick   outerRadius knobRadius outerColor outerBorderColor knobColorIdle knobColorActive outerImage knobImage dynamic (asset paths: the stick pictures; a missing file keeps the drawn disc)
//   Not yet    (anything else): reported as warnings and skipped (their children too).
// Fonts are created from the FreeType atlas (GL): inflate on the GL thread only.
#include "view/ScreenManager.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class ImageView;   // view/ImageView.h
class Button;      // view/Button.h

namespace XmlUI {

// The game's two button looks, shared by the XML attribute (style="glass"|"accent") and the script call Button.SetStyle("accent"):
// glass = Theme tokens glass/glassHi/text + a thin outline (`outline` = its colour, null = the theme's stroke); accent = accent->accentAlt gradient.
// Returns false for an unknown style name (the button is left as it was).
bool applyButtonStyle(Button& b, const std::string& style, const Color* outline = nullptr);

// A style FILE (assets/Styles/<name>): the loaders are supplied by the app once GL is up (the text of an asset, a GL texture from RGBA pixels).
struct StyleLoaders {
    std::function<bool(const std::string& assetPath, std::string& text)> readText;
    std::function<unsigned int(const unsigned char* rgba, int w, int h)> makeTexture;
};
void setStyleLoaders(StyleLoaders loaders);
bool isStyleFile(const std::string& name);                                   // ends with ".xml"
// Applies the file to any view (its fields are reset first, so switching between styles at run time leaves nothing behind). false + err on a problem.
bool applyStyleFile(View& v, const std::string& name, std::string* err = nullptr);

// <Script alpha:src="res://scripts/Pulse.gsrc"/> as a child of a view element: the script that runs ON that view (Unity: a component of it).
// The inflater only records them; Runtime/SceneUi attaches them (one ScriptComponent each) once the views exist.
struct ViewScript { View* view = nullptr; std::string src; int line = 0; };

struct Options {
    // alpha:onClick="name" -> the callback to run, given the handler name and the view it sits on (the view's own scripts can answer it).
    // An empty function = nobody handles it (a warning is recorded).
    std::function<std::function<void()>(const std::string& handler, View* view)> clickFactory;
    std::vector<ViewScript>* scripts = nullptr;      // out: every <Script> found under a view element (null = they are ignored)
    std::vector<std::string>* warnings = nullptr;
    // <ImageView alpha:src="ui/x.png"> / <Button alpha:icon=...>: loads the asset into the view (needs GL, so the app supplies it). Null = images are skipped.
    std::function<bool(ImageView& iv, const std::string& path)> imageLoader;
    bool worldSpace = false;     // the canvas hangs off a 3D node (Runtime/SceneUi): no full-screen default size, no renderMode warning
};



bool loadTheme(const char* xml, size_t n, std::string& err);   // ui/theme.xml: the @color / @dimen tokens; read once at boot, BEFORE any canvas is inflated
// Rebuilds `screen` from `xml`: its children are cleared first, `arena` owns every view created (it is cleared too).
bool inflateInto(Screen& screen, std::vector<std::unique_ptr<View>>& arena, const char* xml, size_t n, const Options& opt, std::string& err);

} // namespace XmlUI
