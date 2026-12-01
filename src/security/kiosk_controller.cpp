#include "kiosk_controller.h"

#include <QDebug>
#include <QGuiApplication>
#include <QProcess>
#include <QScreen>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QThread>
#include <QWidget>

#if SEB_HAS_QTDBUS
#include <QDBusConnection>
#include <QDBusMessage>
#endif

#if SEB_HAS_X11
#include <X11/Xatom.h>
#include <X11/XF86keysym.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

#ifdef None
#undef None
#endif
#ifdef Bool
#undef Bool
#endif
#ifdef Status
#undef Status
#endif
#ifdef KeyPress
#undef KeyPress
#endif
#ifdef KeyRelease
#undef KeyRelease
#endif
#ifdef FocusIn
#undef FocusIn
#endif
#ifdef FocusOut
#undef FocusOut
#endif
#ifdef Above
#undef Above
#endif
#ifdef Below
#undef Below
#endif
#ifdef Unsorted
#undef Unsorted
#endif
#endif

namespace seb::security {

struct KioskController::X11State
{
#if SEB_HAS_X11
    Display *display = nullptr;
    Window root = 0;
#endif
};

namespace {

#if SEB_HAS_X11
constexpr long kNetWmStateAdd = 1;
constexpr long kNetWmSourceApplication = 1;

bool g_x11GrabHadError = false;

int kioskX11ErrorHandler(Display *display, XErrorEvent *event)
{
    Q_UNUSED(display);
    if (event && event->error_code == BadAccess) {
        g_x11GrabHadError = true;
        return 0;
    }
    return 0;
}

void sendNetWmStateMessage(Display *display, Window root, Window window, Atom stateAtom1, Atom stateAtom2 = 0)
{
    const Atom wmState = XInternAtom(display, "_NET_WM_STATE", False);
    if (wmState == 0 || stateAtom1 == 0) {
        return;
    }

    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.serial = 0;
    event.xclient.send_event = True;
    event.xclient.display = display;
    event.xclient.window = window;
    event.xclient.message_type = wmState;
    event.xclient.format = 32;
    event.xclient.data.l[0] = kNetWmStateAdd;
    event.xclient.data.l[1] = static_cast<long>(stateAtom1);
    event.xclient.data.l[2] = static_cast<long>(stateAtom2);
    event.xclient.data.l[3] = kNetWmSourceApplication;
    event.xclient.data.l[4] = 0;

    XSendEvent(
        display,
        root,
        False,
        SubstructureRedirectMask | SubstructureNotifyMask,
        &event);
}

void grabKeyWithLockMasks(Display *display, Window root, KeySym keysym, unsigned int modifiers)
{
    const KeyCode keycode = XKeysymToKeycode(display, keysym);
    if (keycode == 0) {
        return;
    }

    if (modifiers == AnyModifier) {
        XGrabKey(display, keycode, AnyModifier, root, False, GrabModeAsync, GrabModeAsync);
        return;
    }

    constexpr unsigned int lockPermutations[] = {
        0U,
        LockMask,
        Mod2Mask,
        LockMask | Mod2Mask,
    };

    for (const unsigned int lockMask : lockPermutations) {
        XGrabKey(
            display,
            keycode,
            modifiers | lockMask,
            root,
            False,
            GrabModeAsync,
            GrabModeAsync);
    }
}
#endif

}  // namespace

KioskController::KioskController(QObject *parent)
    : QObject(parent)
    , x11_(std::make_unique<X11State>())
{
}

KioskController::~KioskController()
{
    deactivate();
}

bool KioskController::isX11Session()
{
#if SEB_HAS_X11
    if (qEnvironmentVariableIsEmpty("DISPLAY")) {
        return false;
    }
    const QString platform = QGuiApplication::platformName();
    return platform.compare(QStringLiteral("xcb"), Qt::CaseInsensitive) == 0;
#else
    return false;
#endif
}

bool KioskController::isActive() const
{
    return active_;
}

bool KioskController::setKdeGlobalShortcutsBlocked(bool blocked) const
{
#if SEB_HAS_QTDBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusMessage message = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.kglobalaccel"),
            QStringLiteral("/kglobalaccel"),
            QStringLiteral("org.kde.KGlobalAccel"),
            QStringLiteral("blockGlobalShortcuts"));
        message << blocked;
        const QDBusMessage reply = bus.call(message, QDBus::Block, 1500);
        if (reply.type() != QDBusMessage::ErrorMessage) {
            return true;
        }
        qDebug() << "KGlobalAccel D-Bus call failed:" << reply.errorMessage();
    }
#endif

    const QString dbusSend = QStandardPaths::findExecutable(QStringLiteral("dbus-send"));
    if (dbusSend.isEmpty()) {
        return false;
    }

    const int exitCode = QProcess::execute(
        dbusSend,
        {
            QStringLiteral("--session"),
            QStringLiteral("--print-reply"),
            QStringLiteral("--reply-timeout=1500"),
            QStringLiteral("--dest=org.kde.kglobalaccel"),
            QStringLiteral("/kglobalaccel"),
            QStringLiteral("org.kde.KGlobalAccel.blockGlobalShortcuts"),
            QStringLiteral("boolean:%1").arg(blocked ? QStringLiteral("true") : QStringLiteral("false")),
        });
    return exitCode == 0;
}

void KioskController::startKdeShortcutWatchdog()
{
    if (kdeWatchdog_) {
        return;
    }

    const QString dbusSend = QStandardPaths::findExecutable(QStringLiteral("dbus-send"));
    if (dbusSend.isEmpty()) {
        return;
    }

    auto *watchdog = new QProcess(this);
    watchdog->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    // Keep stdin open as long as SEB is alive. Even if SEB crashes or receives SIGKILL,
    // the kernel closes the pipe, `cat` exits immediately, and KDE shortcuts are restored.
    watchdog->start(
        QStringLiteral("/bin/sh"),
        {
            QStringLiteral("-c"),
            QStringLiteral(
                "cat >/dev/null 2>&1; "
                "exec \"$1\" --session --type=method_call "
                "--dest=org.kde.kglobalaccel /kglobalaccel "
                "org.kde.KGlobalAccel.blockGlobalShortcuts boolean:false >/dev/null 2>&1"),
            QStringLiteral("seb-kiosk-watchdog"),
            dbusSend,
        });

    if (watchdog->waitForStarted(1000)) {
        kdeWatchdog_ = watchdog;
    } else {
        qWarning() << "Could not start KDE shortcut recovery watchdog:" << watchdog->errorString();
        watchdog->deleteLater();
    }
}

void KioskController::stopKdeShortcutWatchdog()
{
    if (!kdeWatchdog_) {
        return;
    }

    QProcess *watchdog = kdeWatchdog_;
    kdeWatchdog_ = nullptr;

    watchdog->closeWriteChannel();
    if (!watchdog->waitForFinished(1500)) {
        watchdog->terminate();
        if (!watchdog->waitForFinished(500)) {
            watchdog->kill();
            watchdog->waitForFinished(500);
        }
    }
    watchdog->deleteLater();
}

bool KioskController::installX11KeyGrabs(QString *error)
{
#if SEB_HAS_X11
    removeX11KeyGrabs();

    Display *display = XOpenDisplay(nullptr);
    if (!display) {
        if (error) {
            *error = QStringLiteral("Unable to open X11 display connection for Linux kiosk mode.");
        }
        return false;
    }

    const Window root = DefaultRootWindow(display);
    g_x11GrabHadError = false;
    auto *previousHandler = XSetErrorHandler(kioskX11ErrorHandler);

    // Block Super / Meta keys (including modifier-only launcher tap in KDE Plasma) and Menu key.
    grabKeyWithLockMasks(display, root, XK_Super_L, AnyModifier);
    grabKeyWithLockMasks(display, root, XK_Super_R, AnyModifier);
    grabKeyWithLockMasks(display, root, XK_Menu, AnyModifier);

    // Block Alt-based window switching, KRunner, window menu, and Alt+F4.
    grabKeyWithLockMasks(display, root, XK_Tab, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Tab, Mod1Mask | ShiftMask);
    grabKeyWithLockMasks(display, root, XK_ISO_Left_Tab, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_ISO_Left_Tab, Mod1Mask | ShiftMask);
    grabKeyWithLockMasks(display, root, XK_grave, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_grave, Mod1Mask | ShiftMask);
    grabKeyWithLockMasks(display, root, XK_F1, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_F2, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_F3, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_F4, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_space, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Escape, Mod1Mask);

    // Block system monitor, xkill, terminal, lock screen, and virtual desktop switches.
    grabKeyWithLockMasks(display, root, XK_Escape, ControlMask);
    grabKeyWithLockMasks(display, root, XK_Escape, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Delete, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_BackSpace, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_t, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_l, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Left, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Right, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Up, ControlMask | Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Down, ControlMask | Mod1Mask);

    for (KeySym fk = XK_F1; fk <= XK_F12; ++fk) {
        grabKeyWithLockMasks(display, root, fk, ControlMask);
    }

    // Block PrintScreen and hardware launcher keys.
    grabKeyWithLockMasks(display, root, XK_Print, 0U);
    grabKeyWithLockMasks(display, root, XK_Print, Mod1Mask);
    grabKeyWithLockMasks(display, root, XK_Print, ShiftMask);
    grabKeyWithLockMasks(display, root, XF86XK_Search, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Launch1, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Launch2, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Terminal, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Explorer, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_WWW, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Mail, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Calculator, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_HomePage, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_ScreenSaver, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_PowerOff, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Sleep, AnyModifier);
    grabKeyWithLockMasks(display, root, XF86XK_Suspend, AnyModifier);

    XSync(display, False);
    XSetErrorHandler(previousHandler);

    if (g_x11GrabHadError) {
        qDebug() << "Some X11 key grabs returned BadAccess because another client already held them.";
    }

    x11_->display = display;
    x11_->root = root;

    x11Notifier_ = new QSocketNotifier(ConnectionNumber(display), QSocketNotifier::Read, this);
    connect(x11Notifier_, &QSocketNotifier::activated, this, [this] { drainX11Events(); });
    return true;
#else
    if (error) {
        *error = QStringLiteral("This Safe Exam Browser build was compiled without X11 kiosk support.");
    }
    return false;
#endif
}

void KioskController::removeX11KeyGrabs()
{
#if SEB_HAS_X11
    if (x11Notifier_) {
        x11Notifier_->setEnabled(false);
        x11Notifier_->deleteLater();
        x11Notifier_ = nullptr;
    }

    if (x11_ && x11_->display) {
        XUngrabKey(x11_->display, AnyKey, AnyModifier, x11_->root);
        XSync(x11_->display, False);
        XCloseDisplay(x11_->display);
        x11_->display = nullptr;
        x11_->root = 0;
    }
#endif
}

void KioskController::drainX11Events()
{
#if SEB_HAS_X11
    if (!x11_ || !x11_->display) {
        return;
    }
    while (XPending(x11_->display) > 0) {
        XEvent event{};
        XNextEvent(x11_->display, &event);
    }
#endif
}

bool KioskController::activate(QString *error)
{
    if (active_) {
        return true;
    }

    if (!isX11Session()) {
        if (error) {
            *error = QStringLiteral(
                "This exam requires kiosk mode, which on Linux requires an X11 desktop session "
                "(such as LliureX / KDE Plasma on X11).");
        }
        return false;
    }

    // Start the crash-recovery watchdog before blocking KDE global shortcuts.
    startKdeShortcutWatchdog();
    kdeShortcutsBlocked_ = setKdeGlobalShortcutsBlocked(true);
    if (kdeShortcutsBlocked_) {
        // Give kglobalacceld a brief moment to release its passive X11 grabs.
        QThread::msleep(30);
    } else {
        stopKdeShortcutWatchdog();
    }

    if (!installX11KeyGrabs(error)) {
        if (kdeShortcutsBlocked_) {
            setKdeGlobalShortcutsBlocked(false);
            kdeShortcutsBlocked_ = false;
        }
        stopKdeShortcutWatchdog();
        return false;
    }

    active_ = true;
    qDebug() << "Linux X11 kiosk lockdown activated (KDE global shortcuts blocked:" << kdeShortcutsBlocked_ << ").";
    return true;
}

void KioskController::deactivate()
{
    removeX11KeyGrabs();

    if (kdeShortcutsBlocked_) {
        setKdeGlobalShortcutsBlocked(false);
        kdeShortcutsBlocked_ = false;
    }

    stopKdeShortcutWatchdog();

    if (active_) {
        active_ = false;
        qDebug() << "Linux X11 kiosk lockdown deactivated and desktop shortcuts restored.";
    }
}

void KioskController::applyToWindow(QWidget *window, bool isMainWindow)
{
    if (!window) {
        return;
    }

#if SEB_HAS_X11
    if (!isX11Session()) {
        return;
    }

    const WId wid = window->winId();
    if (wid == 0) {
        return;
    }

    Display *display = XOpenDisplay(nullptr);
    if (!display) {
        return;
    }

    const Window root = DefaultRootWindow(display);
    const Window xwin = static_cast<Window>(wid);

    const Atom above = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
    const Atom skipTaskbar = XInternAtom(display, "_NET_WM_STATE_SKIP_TASKBAR", False);
    const Atom skipPager = XInternAtom(display, "_NET_WM_STATE_SKIP_PAGER", False);

    sendNetWmStateMessage(display, root, xwin, above, skipTaskbar);
    sendNetWmStateMessage(display, root, xwin, skipPager);

    if (isMainWindow) {
        const Atom fullscreen = XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False);
        const Atom sticky = XInternAtom(display, "_NET_WM_STATE_STICKY", False);
        sendNetWmStateMessage(display, root, xwin, fullscreen, sticky);
    }

    XFlush(display);
    XCloseDisplay(display);
#else
    Q_UNUSED(isMainWindow);
#endif
}

void KioskController::enforceWindowFocus(QWidget *window)
{
    if (!window) {
        return;
    }

    if (window->isMinimized()) {
        window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    }

    if (const QScreen *screen = QGuiApplication::primaryScreen()) {
        window->setGeometry(screen->geometry());
    }

    window->showFullScreen();
    window->raise();
    window->activateWindow();
    applyToWindow(window, true);

#if SEB_HAS_X11
    if (!isX11Session()) {
        return;
    }

    const WId wid = window->winId();
    if (wid == 0) {
        return;
    }

    Display *display = XOpenDisplay(nullptr);
    if (!display) {
        return;
    }

    const Window root = DefaultRootWindow(display);
    const Window xwin = static_cast<Window>(wid);
    const Atom activeWindow = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);

    if (activeWindow != 0) {
        XEvent event{};
        event.xclient.type = ClientMessage;
        event.xclient.serial = 0;
        event.xclient.send_event = True;
        event.xclient.display = display;
        event.xclient.window = xwin;
        event.xclient.message_type = activeWindow;
        event.xclient.format = 32;
        event.xclient.data.l[0] = kNetWmSourceApplication;
        event.xclient.data.l[1] = CurrentTime;
        event.xclient.data.l[2] = 0;
        event.xclient.data.l[3] = 0;
        event.xclient.data.l[4] = 0;

        XSendEvent(
            display,
            root,
            False,
            SubstructureRedirectMask | SubstructureNotifyMask,
            &event);
    }

    XRaiseWindow(display, xwin);
    XFlush(display);
    XCloseDisplay(display);
#endif
}

}  // namespace seb::security
