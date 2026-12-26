// Single top-level raster window, one accessible button, one inherited scene socket.
#include "rbd_scene.h"
#include <QApplication>
#include <QAbstractButton>
#include <QSocketNotifier>
#include <QWindow>
#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>
#include <qpa/qwindowsysteminterface.h>
#include <private/qgenericunixeventdispatcher_p.h>
#include <private/qgenericunixfontdatabase_p.h>

struct Screen final : QPlatformScreen {
    QRect geometry() const override { return {0,0,PANEL_W,PANEL_H}; }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGBA8888_Premultiplied; }
};

class Store final : public QPlatformBackingStore {
    RbdClientWin panel{};
    QImage pixels, last;
    QByteArray lastAction;
    int lastChecked=-1;
    QSocketNotifier input{3,QSocketNotifier::Read};
    QAbstractButton *button() const {
        for (auto *w: QApplication::topLevelWidgets())
            if (w->windowHandle()==window()) return qobject_cast<QAbstractButton *>(w);
        return nullptr;
    }
public:
    explicit Store(QWindow *w):QPlatformBackingStore(w) {
        if (rbd_accept(&panel,3,PANEL_W,PANEL_H)) qFatal("Missing RBD panel");
        QObject::connect(&input,&QSocketNotifier::activated,&input,[this] {
            auto *b=button();
            if (!b) return QCoreApplication::exit(1);
            int action=rbd_action(&panel,b->accessibleName().toUtf8().constData());
            if (action==RBD_STALE) return;
            if (action==1 && b->isEnabled() && b->isVisible()) b->click();
            else QCoreApplication::exit(action!=0);
        });
    }
    ~Store() override { rbd_win_destroy(&panel); }
    QPaintDevice *paintDevice() override { return &pixels; }
    void resize(const QSize &s,const QRegion &) override {
        if (s!=QSize(PANEL_W,PANEL_H)) qFatal("Unsupported RBD panel size");
        pixels=QImage(s,QImage::Format_RGBA8888_Premultiplied);
        pixels.fill(Qt::transparent);
    }
    void flush(QWindow *,const QRegion &,const QPoint &) override {
        auto *b=button();
        if (!b || size_t(pixels.sizeInBytes())!=panel.size) qFatal("Invalid RBD panel");
        QByteArray name=b->isVisible() && b->isEnabled()?b->accessibleName().toUtf8():QByteArray();
        int checked=b->isCheckable()?int(b->isChecked()):-1;
        if (pixels==last && name==lastAction && checked==lastChecked) return;
        lastChecked=checked;
        lastAction=name;
        memcpy(rbd_win_back_pixels(&panel),pixels.constBits(),panel.size);
        if ((!name.isEmpty() && rbd_toggle(&panel,name.constData(),0,0,PANEL_W,PANEL_H,checked)) ||
            rbd_win_commit(&panel) || rbd_win_wait_release(&panel,2000))
            return QCoreApplication::exit(1);
        last=pixels;
    }
};

class Integration final : public QPlatformIntegration {
    Screen *screen=new Screen;
    mutable QGenericUnixFontDatabase fonts;
public:
    void initialize() override { QWindowSystemInterface::handleScreenAdded(screen); }
    ~Integration() override { QWindowSystemInterface::handleScreenRemoved(screen); }
    QPlatformFontDatabase *fontDatabase() const override { return &fonts; }
    QAbstractEventDispatcher *createEventDispatcher() const override {
        return QtGenericUnixDispatcher::createUnixEventDispatcher();
    }
    QPlatformWindow *createPlatformWindow(QWindow *w) const override { return new QPlatformWindow(w); }
    QPlatformBackingStore *createPlatformBackingStore(QWindow *w) const override { return new Store(w); }
};

class Plugin final : public QPlatformIntegrationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "rbd.json")
public:
    QPlatformIntegration *create(const QString &key,const QStringList &) override {
        return key=="rbd"?new Integration:nullptr;
    }
};
#include "qt.moc"
