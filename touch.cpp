// =============================================================================
//  touch.cpp  -  Phones and tablets: on-screen controls
//
//  On Android / iOS (or on the desktop with --touch) the game is played with
//  fingers. Every touch is given a role when it lands:
//    a button          ->  that action (fire also turns the view while held)
//    the left side     ->  a floating joystick: walk, push to the rim to sprint
//    anywhere else     ->  drag to look
//  Movement and stance go through isActionPressed() and the movement command,
//  so touch drives exactly the same code as the keyboard. Menus are tapped:
//  a touch that isn't taken here becomes a mouse click (Qt synthesises it).
//  The buttons carry icons drawn by our own rasterizer, the interact button only
//  appears when there is something to use (OPEN a door, SWAP a gun, SEARCH a
//  wall, HOLD an objective), and the layout can be edited and saved.
// =============================================================================
#include "mainwindow.h"
#include "missions.h"
#include <QSettings>
#include <cmath>
#include <algorithm>

using namespace rs;

static const uint32_t T_AMBER = 0xFFFFB43C;

enum TouchButton { TB_FIRE, TB_ADS, TB_RELOAD, TB_JUMP, TB_CROUCH, TB_GRENADE, TB_WEAPON, TB_USE, TB_PAUSE, TB_COUNT };
// x is measured from the frame's right edge, so the cluster sits under the right thumb at any width;
// everything stays above y = 480, clear of the weapon strip, ammo and throwable panels
struct TouchButtonDef { float fromRight, y, r; const char *label; };
static const TouchButtonDef TBUT[TB_COUNT] = {
    {92, 404, 54, "FIRE"},
    {196, 452, 30, "AIM"},
    {196, 372, 27, "RELOAD"},
    {50, 286, 29, "JUMP"},
    {128, 286, 27, "CROUCH"},
    {272, 444, 27, "GRENADE"},
    {50, 206, 25, "WEAPON"},
    {272, 370, 25, "USE"},
    {28, 74, 18, "PAUSE"},
};
// the layout in use: the defaults above, or the player's own (saved in QSettings)
struct TouchLayout { float fromRight, y, r; };
static TouchLayout g_tb[TB_COUNT];
static bool g_tbInit = false;
static void defaultLayout() { for (int b = 0; b < TB_COUNT; b++) g_tb[b] = {TBUT[b].fromRight, TBUT[b].y, TBUT[b].r}; g_tbInit = true; }
static inline float tbX(int b) { return float(W) - g_tb[b].fromRight; }
static inline float tbY(int b) { return g_tb[b].y; }
static inline float tbR(int b) { return g_tb[b].r; }
static const float STICK_R = 62.f;                   // joystick throw, frame pixels
static const float LOOK_GAIN = 1.5f;                 // a finger's drag -> mouse units

enum TouchRole { TR_NONE, TR_STICK, TR_LOOK, TR_BUTTON };
enum TouchCtx { CTX_NONE, CTX_DOOR, CTX_SECRET, CTX_SWAP, CTX_HOLD };

bool MainWindow::touchLive() const
{
    return m_screen == SCR_PLAYING && !m_paused && !m_gs.gameOver && !m_gs.levelComplete && !m_showArmory && !m_killcamActive && !m_touchEdit;
}

// Next weapon that's carried (the [1]-[4] keys, as one button)
static int nextCarriedSlot(const Player &pl)
{
    int cur = 0;
    for (int s = 0; s < SLOT_COUNT; s++) if (pl.slot[s] == pl.curWeapon) cur = s;
    for (int k = 1; k <= SLOT_COUNT; k++) { int s = (cur + k) % SLOT_COUNT; if (pl.slot[s] >= 0) return s; }
    return cur;
}

// What the interact button would do here (it is hidden when nothing is in reach)
int MainWindow::touchContext() const
{
    if (m_campaignRun && m_obj >= 0 && m_obj < MISSIONS[m_mission].objCount &&
        MISSIONS[m_mission].obj[m_obj].type == OBJ_INTERACT && m_objZone >= 0) return CTX_HOLD;
    if (m_nearPickup >= 0) return CTX_SWAP;
    if (m_nearSecret) return CTX_SECRET;
    if (m_nearDoor) return CTX_DOOR;
    return CTX_NONE;
}

void MainWindow::touchDown(int id, QPointF f)
{
    Player &pl = m_gs.player;
    if (!g_tbInit) defaultLayout();
    TouchPt t; t.start = t.last = f;
    const int ctx = touchContext();
    for (int b = 0; b < TB_COUNT; b++) {
        if (b == TB_USE && ctx == CTX_NONE) continue;                 // hidden: not a button right now
        float dx = float(f.x()) - tbX(b), dy = float(f.y()) - tbY(b);
        if (dx * dx + dy * dy > tbR(b) * tbR(b) * 1.3f) continue;
        t.role = TR_BUTTON; t.btn = b;
        switch (b) {
        case TB_FIRE:    m_lmb = true; tryFire(); break;
        case TB_ADS:     pl.adsMode = !pl.adsMode; break;
        case TB_RELOAD:  startReload(); break;
        case TB_JUMP:    if (pl.onGround) m_jumpQueued = true; break;
        case TB_CROUCH:  m_touchCrouch = !m_touchCrouch; break;
        case TB_GRENADE: m_touchThrow = true; startThrow(); break;
        case TB_WEAPON:  selectSlot(nextCarriedSlot(pl)); break;
        case TB_USE:
            if (ctx == CTX_HOLD) m_touchUse = true;                   // held for as long as the finger stays
            else if (!trySwapPickup()) tryOpenDoor();
            break;
        case TB_PAUSE:   m_paused = true; pl.adsMode = false; m_lmb = false; sfx(SND_UI_SELECT, 0.5f); break;
        }
        m_touches[id] = t;
        return;
    }
    bool stickTaken = false;
    for (const auto &kv : m_touches) if (kv.second.role == TR_STICK) stickTaken = true;
    if (!stickTaken && f.x() < W * 0.45f && f.y() > 150.f) {
        t.role = TR_STICK;
        m_stickBase = f; m_stickOn = true;
    } else t.role = TR_LOOK;
    m_touches[id] = t;
}

void MainWindow::touchMove(int id, QPointF f)
{
    auto it = m_touches.find(id);
    if (it == m_touches.end()) return;
    TouchPt &t = it->second;
    if (t.role == TR_STICK) {
        float dx = float(f.x() - m_stickBase.x()), dy = float(f.y() - m_stickBase.y());
        float d = std::sqrt(dx * dx + dy * dy);
        if (d > STICK_R * 1.35f) {                                   // the base follows a thumb that runs away
            float k = (d - STICK_R * 1.35f) / d;
            m_stickBase += QPointF(dx * k, dy * k);
            dx -= dx * k; dy -= dy * k; d = STICK_R * 1.35f;
        }
        float nx = dx / STICK_R, ny = dy / STICK_R, n = std::min(1.f, d / STICK_R);
        if (d > 1e-3f) { nx = dx / d * n; ny = dy / d * n; }
        m_touchMoveX = nx; m_touchMoveY = ny;
        m_touchSprint = d > STICK_R * 1.1f && ny < -0.7f;              // pushed past the rim, forwards: sprint
    } else if (t.role == TR_LOOK || (t.role == TR_BUTTON && t.btn == TB_FIRE)) {
        float dx = float(f.x() - t.last.x()), dy = float(f.y() - t.last.y());
        applyAimDelta(dx * LOOK_GAIN, dy * LOOK_GAIN);
    }
    t.last = f;
}

void MainWindow::touchUp(int id)
{
    auto it = m_touches.find(id);
    if (it == m_touches.end()) return;
    const TouchPt &t = it->second;
    if (t.role == TR_STICK) { m_stickOn = false; m_touchMoveX = m_touchMoveY = 0.f; m_touchSprint = false; }
    if (t.role == TR_BUTTON && t.btn == TB_FIRE) { m_lmb = false; releaseTrigger(); }
    if (t.role == TR_BUTTON && t.btn == TB_GRENADE) m_touchThrow = false;   // updateThrow lets it fly
    if (t.role == TR_BUTTON && t.btn == TB_USE) m_touchUse = false;
    m_touches.erase(it);
}

void MainWindow::touchReset()
{
    std::vector<int> ids;
    for (const auto &kv : m_touches) ids.push_back(kv.first);
    for (int id : ids) touchUp(id);
    m_stickOn = false; m_touchMoveX = m_touchMoveY = 0.f; m_touchSprint = false; m_touchThrow = false; m_touchUse = false;
}

// Is this action held by a finger? (movement digitally; the analog stick goes into the move command)
bool MainWindow::touchAction(KeyAction act) const
{
    switch (act) {
    case ACT_MOVE_FWD:   return m_touchMoveY < -0.3f;
    case ACT_MOVE_BACK:  return m_touchMoveY > 0.3f;
    case ACT_MOVE_LEFT:  return m_touchMoveX < -0.3f;
    case ACT_MOVE_RIGHT: return m_touchMoveX > 0.3f;
    case ACT_SPRINT:     return m_touchSprint;
    case ACT_CROUCH:     return m_touchCrouch;
    case ACT_INTERACT:   return m_touchUse;
    default:             return false;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Drawing: translucent buttons with raster icons, and the joystick
// ─────────────────────────────────────────────────────────────────────────────
static const char *ctxLabel(int ctx)
{
    switch (ctx) {
    case CTX_DOOR:   return "OPEN";
    case CTX_SECRET: return "SEARCH";
    case CTX_SWAP:   return "SWAP";
    case CTX_HOLD:   return "HOLD";
    default:         return "USE";
    }
}

// The resting joystick: a ring with four direction arrows and a knob
static void drawJoystickIcon(rs::Canvas &c, int cx, int cy, float a)
{
    const uint32_t ink = withAlpha(0xFFFFFFFF, int(255 * a));
    c.fillCircle(cx, cy, int(STICK_R), withAlpha(0xFF101418, int(110 * a)));
    c.ring(cx, cy, STICK_R - 2.f, STICK_R, ink);
    const float d = STICK_R - 13.f, k = 7.f;                         // arrow tips just inside the rim
    c.tri(cx, cy - d - k, cx - k, cy - d + 2, cx + k, cy - d + 2, ink);
    c.tri(cx, cy + d + k, cx - k, cy + d - 2, cx + k, cy + d - 2, ink);
    c.tri(cx - d - k, cy, cx - d + 2, cy - k, cx - d + 2, cy + k, ink);
    c.tri(cx + d + k, cy, cx + d - 2, cy - k, cx + d - 2, cy + k, ink);
    c.fillCircle(cx, cy, 22, withAlpha(0xFFFFFFFF, int(70 * a)));
    c.ring(cx, cy, 20.f, 22.f, ink);
}

// One button: disc, rim, an icon of what it does and a short label under the icon
void MainWindow::drawTouchButton(int b, int cx, int cy, int r, bool on, int ctx)
{
    rs::Canvas &c = m_cv;
    c.fillCircle(cx, cy, r, withAlpha(on ? T_AMBER : 0xFF101418, on ? 120 : 95));
    c.ring(cx, cy, float(r) - 1.5f, float(r), withAlpha(on ? T_AMBER : 0xFFFFFFFF, on ? 230 : 130));
    const uint32_t ink = on ? 0xFFFFF0D0 : 0xF0F2F2F2;
    const float s = r * (b == TB_FIRE ? 0.42f : b == TB_PAUSE ? 0.5f : 0.46f);   // icon half-size
    const float iy = cy - (b == TB_PAUSE ? 0.f : r * 0.16f);                    // icon centre, label below it
    const int t = std::max(2, int(r / 11));                                     // stroke width
    auto L = [&](float x0, float y0, float x1, float y1) { c.thickLine(int(cx + x0 * s), int(iy + y0 * s), int(cx + x1 * s), int(iy + y1 * s), ink, t); };
    auto R = [&](float x0, float y0, float x1, float y1) { c.fillRect(int(cx + x0 * s), int(iy + y0 * s), std::max(1, int((x1 - x0) * s)), std::max(1, int((y1 - y0) * s)), ink); };
    auto T = [&](float x0, float y0, float x1, float y1, float x2, float y2) { c.tri(cx + x0 * s, iy + y0 * s, cx + x1 * s, iy + y1 * s, cx + x2 * s, iy + y2 * s, ink); };
    switch (b) {
    case TB_FIRE:                                                    // a cartridge: bullet over a case
        T(-0.32f, -0.25f, 0.32f, -0.25f, 0.f, -1.f);
        R(-0.32f, -0.25f, 0.32f, 0.75f);
        R(-0.42f, 0.8f, 0.42f, 0.98f);
        break;
    case TB_ADS:                                                     // a crosshair
        c.ring(cx, int(iy), s * 0.72f, s * 0.72f + t, ink);
        L(-1.f, 0.f, -0.42f, 0.f); L(0.42f, 0.f, 1.f, 0.f); L(0.f, -1.f, 0.f, -0.42f); L(0.f, 0.42f, 0.f, 1.f);
        c.fillCircle(cx, int(iy), std::max(1, t / 2 + 1), ink);
        break;
    case TB_RELOAD: {                                                // circular arrow
        c.arc(cx, int(iy), s * 0.75f, s * 0.75f + t, 0.6f, 5.6f, ink);
        float ax = std::cos(0.6f) * 0.8f, ay = std::sin(0.6f) * 0.8f;
        T(ax + 0.38f, ay - 0.1f, ax - 0.3f, ay - 0.1f, ax + 0.05f, ay + 0.5f);
        break;
    }
    case TB_JUMP:                                                    // up chevrons over a ground line
        L(-0.7f, -0.05f, 0.f, -0.75f); L(0.f, -0.75f, 0.7f, -0.05f);
        L(-0.7f, 0.45f, 0.f, -0.25f); L(0.f, -0.25f, 0.7f, 0.45f);
        break;
    case TB_CROUCH:                                                  // down chevron onto a ground line
        L(-0.7f, -0.6f, 0.f, 0.1f); L(0.f, 0.1f, 0.7f, -0.6f);
        R(-0.85f, 0.55f, 0.85f, 0.55f + 0.22f);
        break;
    case TB_GRENADE:                                                 // body, lever and pin ring
        c.fillCircle(cx, int(iy + 0.2f * s), int(0.62f * s), ink);
        R(-0.25f, -0.62f, 0.25f, -0.35f);
        L(0.25f, -0.6f, 0.7f, -0.2f);
        c.ring(int(cx - 0.55f * s), int(iy - 0.62f * s), 0.18f * s, 0.18f * s + 1.5f, ink);
        break;
    case TB_WEAPON:                                                  // a gun with a swap arrow
        R(-0.9f, -0.45f, 0.75f, -0.05f);                             // slide
        T(-0.75f, -0.05f, -0.3f, -0.05f, -0.6f, 0.65f);              // grip
        L(0.1f, 0.4f, 0.85f, 0.4f); T(0.95f, 0.4f, 0.65f, 0.2f, 0.65f, 0.6f);
        break;
    case TB_USE:
        if (ctx == CTX_DOOR) {                                       // an open door in its frame
            c.rectOutline(int(cx - 0.6f * s), int(iy - 0.9f * s), int(1.2f * s), int(1.8f * s), ink, std::max(1, t - 1));
            c.quad(cx - 0.6f * s, iy - 0.9f * s, cx + 0.25f * s, iy - 0.65f * s, cx + 0.25f * s, iy + 1.f * s, cx - 0.6f * s, iy + 0.9f * s, ink);
            c.fillCircle(int(cx + 0.08f * s), int(iy + 0.1f * s), std::max(1, t / 2), 0xFF101418);
        } else if (ctx == CTX_SECRET) {                              // a magnifying glass
            c.ring(int(cx - 0.15f * s), int(iy - 0.15f * s), 0.5f * s, 0.5f * s + t, ink);
            L(0.25f, 0.25f, 0.85f, 0.85f);
        } else if (ctx == CTX_SWAP) {                                // swap arrows
            L(-0.8f, -0.3f, 0.7f, -0.3f); T(0.95f, -0.3f, 0.6f, -0.6f, 0.6f, 0.f);
            L(0.8f, 0.35f, -0.7f, 0.35f); T(-0.95f, 0.35f, -0.6f, 0.05f, -0.6f, 0.65f);
        } else {                                                     // hold: a dial filling up
            c.ring(cx, int(iy), 0.7f * s, 0.7f * s + t, ink);
            c.arc(cx, int(iy), 0.f, 0.7f * s, -1.5708f, -1.5708f + 6.2832f * 0.66f, ink);
        }
        break;
    case TB_PAUSE:
        R(-0.55f, -0.6f, -0.15f, 0.6f); R(0.15f, -0.6f, 0.55f, 0.6f);
        break;
    }
    if (b != TB_PAUSE) {
        const char *label = b == TB_USE ? ctxLabel(ctx) : TBUT[b].label;
        int fs = b == TB_FIRE ? 10 : 7;
        text(cx - r, int(cy + r * 0.42f), 2 * r, fs + 4, Qt::AlignCenter, label, on ? QColor(255, 240, 200) : QColor(235, 235, 235, 230), fs, 800, false);
    }
}

void MainWindow::renderTouchControls()
{
    if (!g_tbInit) defaultLayout();
    const Player &pl = m_gs.player;
    bool held[TB_COUNT] = {};
    for (const auto &kv : m_touches) if (kv.second.role == TR_BUTTON) held[kv.second.btn] = true;
    const int ctx = touchContext();
    for (int b = 0; b < TB_COUNT; b++) {
        if (b == TB_USE && ctx == CTX_NONE) continue;                // nothing to use: no button
        bool on = held[b] || (b == TB_ADS && pl.adsMode) || (b == TB_CROUCH && m_touchCrouch) || (b == TB_GRENADE && m_cooking);
        drawTouchButton(b, int(tbX(b)), int(tbY(b)), int(tbR(b)), on, ctx);
    }
    if (int left = pl.throwCount[pl.throwSel]) {                         // grenades left
        text(int(tbX(TB_GRENADE)) - 20, int(tbY(TB_GRENADE) - tbR(TB_GRENADE)) - 12, 40, 12, Qt::AlignCenter, QString("x%1").arg(left), QColor(220, 220, 220), 8, 800, false);
    }
    // the joystick: a ring where the thumb came down, the knob where it is
    if (m_stickOn) {
        int bx = int(m_stickBase.x()), by = int(m_stickBase.y());
        m_cv.fillCircle(bx, by, int(STICK_R), withAlpha(0xFF101418, 70));
        m_cv.ring(bx, by, STICK_R - 2.f, STICK_R, withAlpha(0xFFFFFFFF, 120));
        int kx = bx + int(m_touchMoveX * STICK_R), ky = by + int(m_touchMoveY * STICK_R);
        m_cv.fillCircle(kx, ky, 24, withAlpha(m_touchSprint ? T_AMBER : 0xFFFFFFFF, 150));
    } else drawJoystickIcon(m_cv, 150, 420, 0.55f);                     // where the thumb goes
}

// ─────────────────────────────────────────────────────────────────────────────
//  Layout editor: drag a button to move it, SIZE -/+ for the selected one,
//  RESET to the defaults, SAVE keeps it (QSettings), CANCEL throws it away
// ─────────────────────────────────────────────────────────────────────────────
void MainWindow::loadTouchLayout()
{
    defaultLayout();
    QSettings s("RasterFPS", "RasterFPS");
    if (!s.value("touch/saved", false).toBool()) return;
    for (int b = 0; b < TB_COUNT; b++) {
        QString k = QString("touch/b%1_").arg(b);
        g_tb[b].fromRight = clampf(s.value(k + "x", g_tb[b].fromRight).toFloat(), 10.f, float(W_MAX));
        g_tb[b].y = clampf(s.value(k + "y", g_tb[b].y).toFloat(), 10.f, float(H - 10));
        g_tb[b].r = clampf(s.value(k + "r", g_tb[b].r).toFloat(), 14.f, 80.f);
    }
}

void MainWindow::saveTouchLayout() const
{
    if (m_testMode) return;
    QSettings s("RasterFPS", "RasterFPS");
    s.setValue("touch/saved", true);
    for (int b = 0; b < TB_COUNT; b++) {
        QString k = QString("touch/b%1_").arg(b);
        s.setValue(k + "x", g_tb[b].fromRight); s.setValue(k + "y", g_tb[b].y); s.setValue(k + "r", g_tb[b].r);
    }
}

void MainWindow::openTouchEditor(bool fromPause)
{
    if (!g_tbInit) loadTouchLayout();
    m_touchEdit = true; m_touchEditFromPause = fromPause; m_tbSel = -1;
    touchReset();
    sfx(SND_UI_SELECT, 0.5f);
}

void MainWindow::closeTouchEditor(bool save)
{
    if (save) { saveTouchLayout(); sfx(SND_UPGRADE, 0.6f); }
    else { loadTouchLayout(); sfx(SND_UI_BACK, 0.5f); }
    m_touchEdit = false; m_tbSel = -1;
}

// the editor's toolbar: id, label, x offset from the centre
struct EdBtn { int id; const char *label; int dx; uint32_t col; };
static const EdBtn ED_BTNS[5] = {
    {0, "SIZE -", -260, 0xFF9AA4AE}, {1, "SIZE +", -150, 0xFF9AA4AE}, {2, "RESET", -40, 0xFFFF8A60},
    {3, "CANCEL", 70, 0xFFDDDDDD}, {4, "SAVE", 180, 0xFF4CD27A},
};
static const int ED_Y = 52, ED_W = 100, ED_H = 34;

void MainWindow::renderTouchEditor()
{
    if (!g_tbInit) defaultLayout();
    // dim the scene, then a grid so positions are easy to judge
    for (int i = 0; i < W * H; i++) { uint32_t c = m_pixels[i]; m_pixels[i] = rgb(R(c) / 3, G(c) / 3, B(c) / 3 + 6); }
    for (int x = 0; x < W; x += 40) m_cv.blendRect(x, 0, 1, H, withAlpha(0xFFFFFFFF, 14));
    for (int y = 0; y < H; y += 40) m_cv.blendRect(0, y, W, 1, withAlpha(0xFFFFFFFF, 14));
    text(0, 10, W, 30, Qt::AlignCenter, "EDIT CONTROLS", QColor(255, 255, 255), 24, 900);
    text(0, ED_Y + ED_H + 6, W, 14, Qt::AlignCenter, m_tbSel >= 0 ? QString("%1 SELECTED  -  DRAG IT, OR CHANGE ITS SIZE").arg(TBUT[m_tbSel].label) : QString("TAP A BUTTON TO SELECT IT, DRAG TO MOVE IT"),
         QColor(200, 205, 210), 10, 700, false);
    for (const EdBtn &e : ED_BTNS) {
        int x = W / 2 + e.dx - ED_W / 2;
        bool dis = (e.id < 2 && m_tbSel < 0);
        m_cv.blendRect(x, ED_Y, ED_W, ED_H, withAlpha(0xFF101418, 220));
        m_cv.rectOutline(x, ED_Y, ED_W, ED_H, withAlpha(e.col, dis ? 60 : 200), 2);
        text(x, ED_Y, ED_W, ED_H, Qt::AlignCenter, e.label, dis ? QColor(110, 110, 110) : QColor(qRed(e.col), qGreen(e.col), qBlue(e.col)), 12, 900, false);
    }
    // the joystick lives on the left: shown for reference, it follows the thumb
    drawJoystickIcon(m_cv, 150, 420, 0.8f);
    text(150 - 80, 420 + int(STICK_R) + 6, 160, 12, Qt::AlignCenter, "MOVE (ANYWHERE ON THE LEFT)", QColor(190, 190, 190), 8, 700, false);
    for (int b = 0; b < TB_COUNT; b++) {
        int cx = int(tbX(b)), cy = int(tbY(b)), r = int(tbR(b));
        drawTouchButton(b, cx, cy, r, b == m_tbSel, b == TB_USE ? CTX_DOOR : CTX_NONE);
        if (b == m_tbSel) m_cv.brackets(cx - r - 6, cy - r - 6, 2 * r + 12, 2 * r + 12, 10, T_AMBER, 2);
    }
}

void MainWindow::touchEditPress(QPointF f)
{
    float fx = float(f.x()), fy = float(f.y());
    for (const EdBtn &e : ED_BTNS) {
        int x = W / 2 + e.dx - ED_W / 2;
        if (fx < x || fx >= x + ED_W || fy < ED_Y || fy >= ED_Y + ED_H) continue;
        if (e.id < 2) {
            if (m_tbSel < 0) return;
            g_tb[m_tbSel].r = clampf(g_tb[m_tbSel].r + (e.id == 0 ? -3.f : 3.f), 14.f, 80.f);
            sfx(SND_UI_MOVE, 0.5f);
        } else if (e.id == 2) { defaultLayout(); m_tbSel = -1; sfx(SND_UI_MOVE, 0.5f); }
        else closeTouchEditor(e.id == 4);
        return;
    }
    // the nearest button under the finger
    int best = -1; float bestD = 1e9f;
    for (int b = 0; b < TB_COUNT; b++) {
        float dx = fx - tbX(b), dy = fy - tbY(b), d = dx * dx + dy * dy;
        if (d <= tbR(b) * tbR(b) * 1.4f && d < bestD) { bestD = d; best = b; }
    }
    m_tbSel = best;
    if (best >= 0) { m_tbGrab = QPointF(fx - tbX(best), fy - tbY(best)); sfx(SND_UI_MOVE, 0.4f); }
}

void MainWindow::touchEditDrag(QPointF f)
{
    if (m_tbSel < 0) return;
    float r = tbR(m_tbSel);
    float x = clampf(float(f.x() - m_tbGrab.x()), r, W - r);
    float y = clampf(float(f.y() - m_tbGrab.y()), ED_Y + ED_H + 24 + r, H - r);   // below the toolbar
    g_tb[m_tbSel].fromRight = W - x;
    g_tb[m_tbSel].y = y;
}

// The 4:3 frame letterboxed in a window of any shape (phones are ~20:9)
QRect MainWindow::frameViewport(int ww, int wh) const
{
    if (!m_touchUI) return QRect(0, 0, ww, wh);                     // the desktop window stretches, as it always has
    // a phone's rounded corners and its camera cut-out sit at the short edges in landscape:
    // keep 3% clear on each side so no HUD text lands under them
    float s = std::min(float(ww) * (1.f - 2.f * PHONE_SIDE_MARGIN) / W, float(wh) / H);
    int vw = std::max(1, int(W * s)), vh = std::max(1, int(H * s));
    return QRect((ww - vw) / 2, (wh - vh) / 2, vw, vh);
}
