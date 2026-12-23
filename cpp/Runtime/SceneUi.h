#pragma once
// Runtime/SceneUi.h  --  <UI alpha:ui="..."> nodes: XML canvases registered as screens (see view/XmlInflater.h).
//   enqueue()  sim thread, SimLock held: remembers the canvases a freshly spawned scene asked for (drains the loader's list).
//   pump()     GL thread, every frame from inside onRender() (which holds SimLock - pump must NOT take it again): inflates what was queued
//              (fonts / textures need GL) and registers each canvas as a Screen named after its node. Show it with UI.Push("<node name>").
//   alpha:onClick="name" on a view calls the zero-argument method `name` of the scripts on the UI node (ScriptBridge::SendMessage).
#include <string>
class ImageView;
class View;
namespace SceneUi {
void enqueue();
void pump();
// Script side of ImageView.SetImage(path): queued here (sim thread, SimLock held) and loaded by the next pump() on the GL thread, because a texture
// needs GL. The newest request of a view wins; requests of a scene that is being unloaded are dropped.
void setImage(ImageView* view, const std::string& path);
// Script side of Button.SetStyle("x.xml"): a style file's vector is rasterised into a GL texture the first time it is used, which needs the GL
// thread - so the script's request is queued here and applied by the next pump(). The newest request of a view wins.
void setStyle(View* view, const std::string& styleFile);
// Single-mode unload: drop what the old scene queued and destroy every canvas it created (screens leave SCREENS first). May be called
// from the loader thread: the canvases themselves are destroyed by the next pump() on the GL thread, BEFORE any new canvas is inflated.
void unloadAll();
// The surface changed size: every screen-space canvas takes the new screen size and lays its views out again. The views are NOT rebuilt
// (scripts hold pointers to them).
void onResize(float w, float h);
// World-space canvases (views nested in a 3D node, or <Canvas alpha:renderMode="WorldSpace">): each is anchored to its node's world
// position, projected to the screen every frame (constant pixel size, always facing the camera, drawn over the 3D scene, no depth test).
void drawWorld();                      // GL thread, inside onRender() after the 3D pass, between gBatch.begin() and flush()
bool onTouch(float x, float y);        // true = a world-canvas view took the touch (do not pass it to the screens)
void onTouchUp(float x, float y);
}
