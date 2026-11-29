#include <QApplication>
#include <QScreen>
#include <algorithm>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#endif
#include "mainwindow.h"
#include "multiplayer.h"
#include "web.h"
#include <QTimer>
#ifdef Q_OS_WASM
#include <QThreadPool>
#include <QThread>
#endif

int main(int argc, char *argv[])
{
#ifdef _WIN32
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
        }
    }
    std::ios::sync_with_stdio(true);
    std::cout.clear();
    std::cerr.clear();
#endif
    QApplication app(argc, argv);
    app.setApplicationName("Raster FPS");

    QStringList args = app.arguments();

    // The frame's width: a phone gets its screen's shape (landscape), --width N tries one on the desktop
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    if (QScreen *scr = QGuiApplication::primaryScreen()) {
        QSize sz = scr->size();
        float aspect = float(std::max(sz.width(), sz.height())) / float(std::max(1, std::min(sz.width(), sz.height())));
        W = std::clamp(int(H * aspect * (1.f - 2.f * PHONE_SIDE_MARGIN) + 0.5f) & ~1, 800, W_MAX);
    }
#endif
#ifdef Q_OS_WASM
    // The browser: the frame takes the page's shape. The render workers are web workers the
    // page starts up front (QT_WASM_PTHREAD_POOL_SIZE in fps_game.pro); never ask for more than there are
    if (QScreen *scr = QGuiApplication::primaryScreen()) {
        QSize sz = scr->size();
        float aspect = float(std::max(1, sz.width())) / float(std::max(1, sz.height()));
        W = std::clamp(int(H * aspect + 0.5f) & ~1, 800, W_MAX);
    }
    QThreadPool::globalInstance()->setMaxThreadCount(std::clamp(QThread::idealThreadCount() - 1, 1, 15));
    web::init();
#endif
    int wi = args.indexOf("--width");
    if (wi >= 0 && wi + 1 < args.size()) W = std::clamp(args[wi + 1].toInt() & ~1, 800, W_MAX);

    // Automated loopback network test
    if (args.contains("--test-net")) {
        std::cout << "\n[NET TEST] Running loopback multiplayer handshake test..." << std::endl;
        std::cout.flush();
        bool ok = NetworkManager::runNetworkTest();
        if (ok) {
            std::cout << "[NET TEST] SUCCESS: Client and Host connected, synchronized slots, and exchanged packets!\n" << std::endl;
            std::cout.flush();
            return 0;
        } else {
            std::cerr << "[NET TEST] FAILED: Handshake or slot synchronization timeout.\n" << std::endl;
            std::cerr.flush();
            return 1;
        }
    }

    // Migrate settings helper
    if (args.contains("--migrate-settings")) {
        MainWindow win;
        win.loadSettings();
        return 0;
    }

    MainWindow win;
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    win.enableTouchUI();                                         // a phone: fingers, full screen
#else
    if (args.contains("--touch")) win.enableTouchUI();           // try the phone controls with a mouse
#endif

    // Developer aid: "fps_game --snapshot <dir>" renders scripted scenes to PNGs
    int si = args.indexOf("--snapshot");
    if (si >= 0 && si + 1 < args.size()) return win.snapshot(args[si + 1]) ? 0 : 1;
    // "fps_game --app-icon <png> [yaw pitch]": the frame tools/make_app_icon.py turns into the app icon
    int ai = args.indexOf("--app-icon");
    if (ai >= 0 && ai + 1 < args.size()) {
        float yaw = ai + 2 < args.size() ? args[ai + 2].toFloat() : 0.f, pitch = ai + 3 < args.size() ? args[ai + 3].toFloat() : 0.f;
        return win.renderAppIcon(args[ai + 1], yaw, pitch) ? 0 : 1;
    }

    // Custom player name
    int ni = args.indexOf("--name");
    if (ni >= 0 && ni + 1 < args.size()) {
        win.m_mpPlayerName = args[ni + 1];
    }

    // Direct host CLI option: --host [port]
    int hi = args.indexOf("--host");
    if (hi >= 0) {
        quint16 port = 7777;
        if (hi + 1 < args.size() && !args[hi + 1].startsWith("-")) {
            port = quint16(args[hi + 1].toUShort());
            if (port == 0) port = 7777;
        }
        win.openMultiplayerLobby();
        win.hostMultiplayer();
    }

    // Direct connect CLI option: --connect <address:port>
    int ci = args.indexOf("--connect");
    if (ci >= 0 && ci + 1 < args.size()) {
        win.m_mpInputAddr = args[ci + 1];
        win.openMultiplayerLobby();
        win.joinMultiplayer();
    }

    win.loadSettings();
    if (!args.contains("--profile")) win.enableAudio();          // the profiler runs silent
    win.setWindowTitle("Raster FPS  |  CG Lab  |  Sector War Multiplayer Active");
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS) || defined(Q_OS_WASM)
    win.showFullScreen();
#else
    win.show();
#endif
    // "--profile" (in the browser: page?arg=--profile): times a few scenes, prints the result
    win.m_debugState = args.contains("--debug-state");
    if (args.contains("--profile")) QTimer::singleShot(1500, &win, [&win] { win.profileRun(); });

    return app.exec();
}

