// =============================================================================
//  web.cpp  -  Pointer lock for the browser build (see web.h)
// =============================================================================
#include <QtGlobal>
#include "web.h"

#ifdef Q_OS_WASM
#include <emscripten.h>

// The page side: listeners that lock the pointer on a click and add up the mouse movement
EM_JS(void, rf_init, (), {
    if (globalThis.rfInput) return;
    const rf = globalThis.rfInput = { dx: 0, dy: 0, want: 0, lost: 0, btn: [] };
    // Everything below listens on the window in the capture phase: before Qt's own handlers.

    // Mouse movement while the game is aiming. Without the lock (refused, or not clicked
    // yet) it still turns the view, only the cursor can run into the edge of the screen.
    // Both kinds of event come for the same motion in some browsers: count one kind.
    let kind = '';
    const move = (e) => {
        if (!rf.want) return;
        if (!kind) kind = e.type;
        if (e.type !== kind) return;
        rf.dx += e.movementX || 0; rf.dy += e.movementY || 0;
    };
    window.addEventListener('pointermove', move, true);
    window.addEventListener('mousemove', move, true);

    // Mouse buttons while aiming (fire, sights) are read here, not by Qt: Qt captures the
    // pointer on every press, which a locked pointer forbids, so its handler fails and the
    // shot never arrives. The game takes them from rf.btn each frame (web::takeButton).
    // Menus and the pause screen (rf.want = 0) keep Qt's normal mouse handling.
    const held = new Set();                            // buttons whose press went to the game
    const qtPointers = new Set();                      // pointer presses Qt saw (menu clicks)
    window.addEventListener('pointerdown', (e) => {
        if (e.pointerType === 'touch') return;
        if (!rf.want) { qtPointers.add(e.pointerId); return; }
        e.stopImmediatePropagation();                  // keep it from Qt; mousedown follows
    }, true);
    window.addEventListener('pointerup', (e) => {
        if (e.pointerType === 'touch') return;
        if (qtPointers.delete(e.pointerId)) return;    // Qt had the press: it gets the release
        if (rf.want || held.size) e.stopImmediatePropagation();
    }, true);
    window.addEventListener('mousedown', (e) => {
        if (!rf.want) return;
        e.preventDefault();                            // no text selection, focus stays on the game
        if (!held.has(e.button)) { held.add(e.button); rf.btn.push(e.button * 2 + 1); }
    }, true);
    window.addEventListener('mouseup', (e) => {
        if (!held.delete(e.button)) return;
        e.preventDefault();
        rf.btn.push(e.button * 2);
    }, true);
    window.addEventListener('contextmenu', (e) => { if (rf.want || held.size) e.preventDefault(); }, true);

    // A click on the game while it wants the pointer: lock it to the clicked element
    const lock = (e) => {
        if (!rf.want || document.pointerLockElement) return;
        const el = (e.target && e.target.requestPointerLock) ? e.target : document.body;
        try { const p = el.requestPointerLock(); if (p && p.catch) p.catch((err) => console.log('pointer lock:', err.name, err.message)); }
        catch (err) { console.log('pointer lock:', err.name, err.message); }
    };
    window.addEventListener('click', lock, true);
    // Esc: the browser takes the pointer back, and the game pauses. A lock that ends within
    // a moment of starting was refused (window not focused, browser policy), not Esc'd.
    let since = 0;
    document.addEventListener('pointerlockchange', () => {
        if (document.pointerLockElement) { since = performance.now(); return; }
        if (since && rf.want && performance.now() - since > 400) rf.lost = 1;
        since = 0;
    });
    document.addEventListener('pointerlockerror', () => console.log('pointer lock refused'));
});

EM_JS(void, rf_set_want, (int want), {
    const rf = globalThis.rfInput;
    if (!rf) return;
    rf.want = want;
    if (!want && document.pointerLockElement) document.exitPointerLock();
});

EM_JS(int, rf_take_lost, (), {
    const rf = globalThis.rfInput;
    if (!rf || !rf.lost) return 0;
    rf.lost = 0;
    return 1;
});

EM_JS(double, rf_take_dx, (), {
    const rf = globalThis.rfInput;
    if (!rf) return 0;
    const v = rf.dx; rf.dx = 0; return v;
});

EM_JS(double, rf_take_dy, (), {
    const rf = globalThis.rfInput;
    if (!rf) return 0;
    const v = rf.dy; rf.dy = 0; return v;
});

// The final blit through WebGL 2: one texture, one rectangle, nearest-pixel stretching.
// The frame is ARGB32 (bytes B,G,R,A in memory): uploaded as RGBA, the shader swaps red/blue.
EM_JS(int, rf_present_init, (), {
    if (globalThis.rfGL) return 1;
    const c = document.createElement('canvas');
    c.id = 'rfview';
    c.style.cssText = 'position:fixed;left:0;top:0;width:100vw;height:100vh;pointer-events:none;z-index:5;image-rendering:pixelated;';
    const gl = c.getContext('webgl2', { alpha: false, antialias: false, depth: false, stencil: false,
                                        premultipliedAlpha: false, preserveDrawingBuffer: false, desynchronized: true });
    if (!gl) return 0;
    const sh = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s);
                                if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw gl.getShaderInfoLog(s); return s; };
    const prog = gl.createProgram();
    try {
        gl.attachShader(prog, sh(gl.VERTEX_SHADER, '#version 300 es\nin vec2 p; out vec2 uv;\n' +
            'void main() { uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5); gl_Position = vec4(p, 0.0, 1.0); }'));
        gl.attachShader(prog, sh(gl.FRAGMENT_SHADER, '#version 300 es\nprecision mediump float; in vec2 uv; uniform sampler2D t; out vec4 o;\n' +
            'void main() { o = vec4(texture(t, uv).bgr, 1.0); }'));
    } catch (e) { console.log('present: shader', e); return 0; }
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return 0;
    gl.useProgram(prog);
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(prog, 'p');
    gl.enableVertexAttribArray(loc);
    gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 4);
    document.body.appendChild(c);
    globalThis.rfGL = { c, gl, w: 0, h: 0, copy: null, shared: true };
    return 1;
});

EM_JS(void, rf_present, (int ptr, int w, int h, int dw, int dh, int vx, int vy, int vw, int vh), {
    const g = globalThis.rfGL;
    if (!g) return;
    const gl = g.gl;
    g.c.style.display = '';
    if (g.c.width !== dw || g.c.height !== dh) { g.c.width = dw; g.c.height = dh; }
    let px = HEAPU8.subarray(ptr, ptr + w * h * 4);
    if (!g.shared) {                                   // a browser that won't read shared memory: copy out
        if (!g.copy || g.copy.length !== px.length) g.copy = new Uint8Array(px.length);
        g.copy.set(px); px = g.copy;
    }
    try {
        if (g.w !== w || g.h !== h) { gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, px); g.w = w; g.h = h; }
        else gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, px);
    } catch (e) {
        if (g.shared) { g.shared = false; g.w = 0; return; }   // try again next frame through a copy
        throw e;
    }
    gl.viewport(0, 0, dw, dh);
    gl.clearColor(0, 0, 0, 1);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.viewport(vx, dh - vy - vh, vw, vh);             // GL counts rows from the bottom
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
});

EM_JS(void, rf_present_hide, (), {
    if (globalThis.rfGL) globalThis.rfGL.c.style.display = 'none';
});

EM_JS(int, rf_take_button, (), {
    const rf = globalThis.rfInput;
    if (!rf || !rf.btn.length) return -1;
    return rf.btn.shift();
});

EM_JS(void, rf_release_all, (), {
    const rf = globalThis.rfInput;
    if (rf) rf.btn.length = 0;
});

EM_JS(void, rf_publish, (const char *json), {
    globalThis.rfState = UTF8ToString(json);
});

namespace web {
void publishState(const char *json) { rf_publish(json); }
int takeButton() { return rf_take_button(); }
void clearButtons() { rf_release_all(); }
bool presentInit() { return rf_present_init() != 0; }
void present(const uint32_t *pixels, int w, int h, int dw, int dh, int vx, int vy, int vw, int vh)
{
    rf_present(int(reinterpret_cast<uintptr_t>(pixels)), w, h, dw, dh, vx, vy, vw, vh);
}
void presentHide() { rf_present_hide(); }
void init() { rf_init(); }
void setWantLock(bool want) { rf_set_want(want ? 1 : 0); }
bool takeLockLost() { return rf_take_lost() != 0; }
void takeMovement(float &dx, float &dy) { dx = float(rf_take_dx()); dy = float(rf_take_dy()); }
}
#endif
