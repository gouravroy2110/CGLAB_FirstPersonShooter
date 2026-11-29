// =============================================================================
//  web.h  -  The browser build (Qt for WebAssembly): mouse look through pointer lock
// =============================================================================
//  A web page can't move the mouse cursor back to the middle of the window the way
//  the desktop game does, so in a browser the game asks for pointer lock (the cursor
//  disappears and the browser reports how far the mouse moved). Esc gives the pointer
//  back: the game then pauses. Everywhere else these do nothing.
#pragma once

namespace web {
#include <cstdint>
#ifdef Q_OS_WASM
// The final blit: the finished frame (every pixel already drawn on the CPU) goes to a canvas
// as a texture, and the graphics card only stretches it to the window. Qt's own path converts
// and copies the whole enlarged frame on the main thread, which cost more than drawing it.
bool presentInit();                   // false: no WebGL here, keep painting through Qt
void present(const uint32_t *pixels, int w, int h, int dw, int dh, int vx, int vy, int vw, int vh);
void presentHide();                   // back to Qt's painting (the raster zoom view)
void init();                          // once, at start-up: installs the page listeners
void setWantLock(bool want);          // while true, a click on the game takes the pointer
bool takeLockLost();                  // true once after the browser gave the pointer back (Esc)
void takeMovement(float &dx, float &dy);   // mouse movement since the last call, CSS pixels
int  takeButton();                    // next mouse button change while aiming: button*2 + pressed, or -1
void clearButtons();
void publishState(const char *json);   // tests: globalThis.rfState
#else
inline int  takeButton() { return -1; }
inline void clearButtons() {}
inline void publishState(const char *) {}
inline bool presentInit() { return false; }
inline void present(const uint32_t *, int, int, int, int, int, int, int, int) {}
inline void presentHide() {}
inline void init() {}
inline void setWantLock(bool) {}
inline bool takeLockLost() { return false; }
inline void takeMovement(float &dx, float &dy) { dx = dy = 0.f; }
#endif
}
