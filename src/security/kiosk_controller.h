#pragma once

#include <QObject>
#include <QProcess>
#include <QString>

#include <memory>

QT_BEGIN_NAMESPACE
class QSocketNotifier;
class QWidget;
QT_END_NAMESPACE

namespace seb::security {

class KioskController : public QObject
{
    Q_OBJECT

public:
    explicit KioskController(QObject *parent = nullptr);
    ~KioskController() override;

    static bool isX11Session();
    static void applyToWindow(QWidget *window, bool isMainWindow);
    static void enforceWindowFocus(QWidget *window);

    bool activate(QString *error = nullptr);
    void deactivate();
    bool isActive() const;

private:
    struct X11State;

    bool setKdeGlobalShortcutsBlocked(bool blocked) const;
    void startKdeShortcutWatchdog();
    void stopKdeShortcutWatchdog();
    bool installX11KeyGrabs(QString *error);
    void removeX11KeyGrabs();
    void drainX11Events();

    std::unique_ptr<X11State> x11_;
    QSocketNotifier *x11Notifier_ = nullptr;
    QProcess *kdeWatchdog_ = nullptr;
    bool kdeShortcutsBlocked_ = false;
    bool active_ = false;
};

}  // namespace seb::security
