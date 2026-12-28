#include "overlay.h"
#include "draw.h"
#include "rig.h"
#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPaintEvent>
#include <QRandomGenerator>
#include <QScreen>
#include <QSocketNotifier>
#include <algorithm>
#include <cmath>
#include <fcntl.h>
#include <functional>
#include <linux/input.h>
#include <unistd.h>

namespace {
QString pondKeyX(int i) { return i == 0 ? QStringLiteral("pondX") : QString("pondX%1").arg(i); }
QString pondKeyY(int i) { return i == 0 ? QStringLiteral("pondY") : QString("pondY%1").arg(i); }
QString pondKeySize(int i) { return i == 0 ? QStringLiteral("pondSize") : QString("pondSize%1").arg(i); }
constexpr double kPondDefX[Motion::kMaxPonds] = {18.0, 82.0, 20.0, 78.0};
constexpr double kPondDefY[Motion::kMaxPonds] = {80.0, 26.0, 26.0, 72.0};
} // namespace

/** @brief Subscribe to mouse events and ask Hyprland for accelerated coordinates. */
Overlay::Overlay(Backend &backend) : model(backend) {
    clock.start();
    auto fmt = format();
    fmt.setAlphaBufferSize(8);
    setFormat(fmt);
    setFlags(Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    using Layer = LayerShellQt::Window;
    auto layer = Layer::get(this);
    layer->setScope("catcursor");
    layer->setLayer(Layer::LayerOverlay);
    layer->setExclusiveZone(-1);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    layer->setAnchors(
        Layer::Anchors{Layer::AnchorLeft, Layer::AnchorRight, Layer::AnchorTop, Layer::AnchorBottom});
    resize(screen()->size());
    QString path = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" +
                   qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    socketPath = path + "/.socket.sock";
    connect(&ipc, &QLocalSocket::connected, this, [this] { ipc.write("/cursorpos"); });
    connect(&tugIpc, &QLocalSocket::connected, this, [this] { tugIpc.write(tugCmd); });
    connect(&tugIpc, &QLocalSocket::readyRead, this, [this] { (void)tugIpc.readAll(); });
    connect(&tugIpc, &QLocalSocket::disconnected, this, [this] { tugPending = false; });
    connect(&tugIpc, &QLocalSocket::errorOccurred, this, [this](auto) {
        tugPending = false;
        tugIpc.abort();
    });
    connect(&ipc, &QLocalSocket::readyRead, this, [this] { reply += ipc.readAll(); });
    connect(&ipc, &QLocalSocket::errorOccurred, this, [this](auto error) {
        if (error != QLocalSocket::PeerClosedError) {
            qCritical() << "event=cursor_ipc_failed" << ipc.errorString();
            QCoreApplication::exit(1);
        }
    });
    connect(&ipc, &QLocalSocket::disconnected, this, [this] {
        pending = false;
        auto parts = reply.trimmed().split(',');
        bool okX = false, okY = false;
        int x = parts.value(0).toInt(&okX), y = parts.value(1).toInt(&okY);
        if (!okX || !okY) {
            qCritical() << "event=invalid_position" << reply;
            QCoreApplication::exit(1);
            return;
        }
        double before = motion.dizzy, happy = motion.happy;
        motion.move({double(x), double(y)}, now());
        if (motion.dizzy != before)
            play("fall");
        else if (motion.happy != happy && now() - happy > 1)
            play("purr");
    });
    connect(&events, &QLocalSocket::readyRead, this, [this] {
        while (events.canReadLine()) {
            const auto line = events.readLine();
            if (line.startsWith("openwindow>>") && !motion.movieActive)
                motion.sit = now();
            if (line.startsWith("fullscreen>>")) {
                motion.fullscreenActive = (line.mid(12).trimmed() == "1");
                if (model.active() && timer.interval() != 16)
                    timer.start(16);
                queryFullscreen();
            } else if (line.startsWith("workspace>>") || line.startsWith("workspacev2>>") ||
                       line.startsWith("focusedmon>>") || line.startsWith("focusedmonv2>>") ||
                       line.startsWith("closewindow>>") || line.startsWith("movewindow>>") ||
                       line.startsWith("movewindowv2>>")) {
                queryFullscreen();
            }
            // A config reload restores the compositor's own cursor settings.
            if (line.startsWith("configreloaded>>") && replacing)
                setReplacement(false);
        }
    });
    connect(&fsIpc, &QLocalSocket::connected, this, [this] { fsIpc.write("j/activeworkspace"); });
    connect(&fsIpc, &QLocalSocket::readyRead, this, [this] { fsReply += fsIpc.readAll(); });
    connect(&fsIpc, &QLocalSocket::errorOccurred, this, [this](auto error) {
        if (error != QLocalSocket::PeerClosedError) {
            qWarning() << "event=fullscreen_ipc_failed" << fsIpc.errorString();
            fsPending = false;
            fsQueued = false;
            fsIpc.abort();
        }
    });
    connect(&fsIpc, &QLocalSocket::disconnected, this, [this] {
        fsPending = false;
        const auto doc = QJsonDocument::fromJson(fsReply);
        if (doc.isObject()) {
            bool hasFs = doc.object().value("hasfullscreen").toBool(false);
            if (hasFs != motion.fullscreenActive) {
                motion.fullscreenActive = hasFs;
                if (model.active() && timer.interval() != 16)
                    timer.start(16);
            }
        }
        if (fsQueued) {
            fsQueued = false;
            queryFullscreen();
        }
    });
    events.connectToServer(path + "/.socket2.sock");
    queryFullscreen();
    // Listen only for output volume changes; never open a keyboard device.
    connect(&volumeEvents, &QProcess::readyReadStandardOutput, this, [this] {
        while (volumeEvents.canReadLine()) {
            if (volumeEvents.readLine().contains("change' on sink #") && model.active() &&
                now() - volumeChange > .3) {
                volumeChange = now();
                model.speak();
            }
        }
    });
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    volumeEvents.setProcessEnvironment(env);
    volumeEvents.start("/usr/bin/pactl", {"subscribe"});
    guard.setProcessChannelMode(QProcess::ForwardedChannels);
    connect(&guard, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (replacing || code != 0 || status != QProcess::NormalExit) {
            qCritical("event=pointer_guard_failed code=%d", code);
            QCoreApplication::exit(1);
        }
    });
    connect(&guard, &QProcess::errorOccurred, this, [](auto error) {
        qCritical() << "event=pointer_guard_error" << error;
        QCoreApplication::exit(1);
    });
    QDir mice("/dev/input/by-id");
    const auto files = mice.entryList({"*-event-mouse"}, QDir::System | QDir::Files);
    if (files.empty())
        qFatal("event=no_mouse");
    for (const auto &name : files) {
        int fd = ::open(QFile::encodeName(mice.filePath(name)), O_NONBLOCK | O_RDONLY | O_CLOEXEC);
        auto device = new QFile(this);
        if (fd < 0 ||
            !device->open(fd, QIODevice::ReadOnly | QIODevice::Unbuffered, QFileDevice::AutoCloseHandle))
            qFatal("event=mouse_open_failed device=%s", qPrintable(name));
        auto notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this, device] { mouse(device); });
    }
    QDir kbds("/dev/input/by-id");
    const auto kbdFiles = kbds.entryList({"*-event-kbd"}, QDir::System | QDir::Files);
    int kbdCount = 0;
    for (const auto &name : kbdFiles) {
        int fd = ::open(QFile::encodeName(kbds.filePath(name)), O_NONBLOCK | O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        auto device = new QFile(this);
        if (!device->open(fd, QIODevice::ReadOnly | QIODevice::Unbuffered, QFileDevice::AutoCloseHandle))
            continue;
        kbdCount++;
        auto notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this, device] { keyboard(device); });
    }
    connect(&model, &Backend::meow, this, [this] {
        motion.voice = now();
        play("voice-" + model.data().value("animal").toString());
    });
    connect(&model, &Backend::changed, this, [this] {
        if (!model.active() || !model.data().value("replace").toBool())
            setReplacement(false);
        setVisible(model.active());
        if (model.active()) {
            if (!wasActive) {
                resetCatTiming();
                queryFullscreen();
            }
            dirty = true;
            timer.start(16);
        } else {
            timer.stop();
            tugIpc.abort();
            tugPending = false;
            wasTugging = false;
            motion.leftDown = motion.rightDown = motion.middleDown = false;
            motion.held = motion.grabbed = motion.ball2.grabbed = false;
            grabbedBallIdx = -1;
            deskPressPending = false;
            motion.draggingDesk = false;
            pondPressPending = false;
            pondPressIdx = -1;
            motion.draggingPond = false;
            motion.draggingPondIdx = -1;
            motion.catVel = {};
            motion.cat2Vel = {};
            motion.buddyVel = {};
        }
        wasActive = model.active();
        bool yarnNow = model.data().value("yarn").toBool();
        if (yarnNow && !prevYarn) {
            QPointF base = motion.catReady ? motion.catPos : QPointF(width() * .5, height() * .5);
            double maxX = std::max(24.0, width() - 24.0);
            double maxY = std::max(24.0, height() - 24.0);
            motion.ball = QPointF(std::clamp(base.x() + 95.0, 24.0, maxX),
                                  std::clamp(base.y() + 15.0, 24.0, maxY));
            motion.ballZ = 30.0;
            motion.ballVz = 180.0;
            motion.speed = QPointF(140.0, -40.0);
            motion.ballThrownAt = now();
            motion.ball2.pos = QPointF(std::clamp(base.x() - 110.0, 24.0, maxX),
                                       std::clamp(base.y() - 20.0, 24.0, maxY));
            motion.ball2.z = 28.0;
            motion.ball2.vz = 150.0;
            motion.ball2.speed = QPointF(-120.0, 35.0);
            motion.ball2.thrownAt = now();
            motion.ball2.style = 1;
            motion.ball2Ready = true;
        }
        bool pondEnabled = model.data().value("pondEnabled", true).toBool();
        int desiredPonds = pondEnabled ? std::clamp(model.data().value("pondCount", 1).toInt(), 1, Motion::kMaxPonds) : 0;
        for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
            KoiPond &pd = motion.pondAt(pi);
            if (pi < desiredPonds) {
                double sc = std::clamp(model.data().value(pondKeySize(pi), 100).toDouble() * .01, .5, 1.8);
                double padX = pd.rx * sc + 26.0;
                double padY = pd.ry * sc + 36.0;
                double px = std::clamp(width() * model.data().value(pondKeyX(pi), kPondDefX[pi]).toDouble() * .01,
                                       std::min(width() * .5, padX), std::max(width() * .5, width() - padX));
                double py = std::clamp(height() * model.data().value(pondKeyY(pi), kPondDefY[pi]).toDouble() * .01,
                                       std::min(height() * .5, padY), std::max(height() * .5, height() - padY));
                pd.persistent = true;
                if (!pd.active)
                    pd.spawn({px, py}, now(), sc);
                else
                    pd.scale = sc;
            } else {
                pd.active = false;
                if (motion.draggingPondIdx == pi) {
                    motion.draggingPondIdx = -1;
                    motion.draggingPond = false;
                    pondPressPending = false;
                    pondPressIdx = -1;
                }
            }
        }
        prevYarn = yarnNow;
        if (!yarnNow) {
            motion.grabbed = false;
            motion.ball2.grabbed = false;
            grabbedBallIdx = -1;
        }
        for (auto sound : sounds)
            sound->setVolume(model.data().value("volume").toFloat() / 100);
    });
    prevYarn = model.data().value("yarn").toBool();
    motion.ball = {width() * .36, height() * .46};
    motion.ballZ = 36.0;
    motion.ballVz = 100.0;
    motion.ball2.pos = {width() * .64, height() * .54};
    motion.ball2.z = 28.0;
    motion.ball2.vz = 140.0;
    motion.ball2.style = 1;
    motion.ball2Ready = true;
    if (model.data().value("pondEnabled", true).toBool()) {
        int desiredPonds = std::clamp(model.data().value("pondCount", 1).toInt(), 1, Motion::kMaxPonds);
        for (int pi = 0; pi < desiredPonds; ++pi) {
            KoiPond &pd = motion.pondAt(pi);
            double sc = std::clamp(model.data().value(pondKeySize(pi), 100).toDouble() * .01, .5, 1.8);
            double padX = pd.rx * sc + 26.0;
            double padY = pd.ry * sc + 36.0;
            double px = std::clamp(width() * model.data().value(pondKeyX(pi), kPondDefX[pi]).toDouble() * .01,
                                   std::min(width() * .5, padX), std::max(width() * .5, width() - padX));
            double py = std::clamp(height() * model.data().value(pondKeyY(pi), kPondDefY[pi]).toDouble() * .01,
                                   std::min(height() * .5, padY), std::max(height() * .5, height() - padY));
            pd.persistent = true;
            pd.spawn({px, py}, now(), sc);
        }
    }
    connect(&timer, &QTimer::timeout, this, &Overlay::tick);
    timer.setTimerType(Qt::PreciseTimer);
    timer.start(16);
    show();
    qInfo("event=overlay_started devices=%lld keyboards=%d", static_cast<long long>(files.size()), kbdCount);
}
/** @brief Keep the recovery process outside the application's systemd unit.
 * The pipe closes on a crash. A missed heartbeat covers a frozen GUI too.
 */
void Overlay::setReplacement(bool enable) {
    if (replacing == enable)
        return;
    replacing = enable;
    if (enable) {
        const QString script = QStringLiteral(R"SH(
set -eu
hyprctl getoption cursor:invisible | grep -q '^bool: false$' || exit 2
trap 'hyprctl eval "hl.config({cursor={invisible=false}})"' EXIT
trap 'exit 1' TERM HUP INT
hyprctl eval 'hl.config({cursor={invisible=true}})'
while read -rt 3 beat; do
    [[ "$beat" == stop ]] && exit 0
done
exit 3
)SH");
        guard.start(
            "/usr/bin/systemd-run",
            {"--user", "--pipe", "--wait", "--quiet", "--collect", "--expand-environment=no",
             "--setenv=HYPRLAND_INSTANCE_SIGNATURE=" + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE"),
             "/usr/bin/bash", "-c", script});
        heartbeat = -1;
    } else {
        guard.write("stop\n");
        guard.closeWriteChannel();
        if (guard.state() != QProcess::NotRunning && !guard.waitForFinished(2000))
            qCritical("event=pointer_restore_timeout");
    }
}
/** @brief Stop helper processes on normal shutdown. */
Overlay::~Overlay() {
    setReplacement(false);
    volumeEvents.terminate();
    if (volumeEvents.state() != QProcess::NotRunning)
        volumeEvents.waitForFinished(1000);
}
/** @brief Coalesce many physical reports into one compositor request per frame. */
void Overlay::query() {
    // Compositor warps can move the pointer without a physical mouse report.
    if ((!dirty && now() - lastQuery < .4) || pending)
        return;
    lastQuery = now();
    dirty = false;
    pending = true;
    reply.clear();
    ipc.connectToServer(socketPath);
}
/** @brief Query the active Hyprland workspace for fullscreen state without blocking. */
void Overlay::queryFullscreen() {
    if (socketPath.isEmpty())
        return;
    if (fsPending) {
        fsQueued = true;
        return;
    }
    fsPending = true;
    fsReply.clear();
    fsIpc.connectToServer(socketPath);
}
/** @brief Compute the floor anchor for the movie-mode popcorn bucket matching rig.cpp seats. */
QPointF Overlay::moviePopcornPos() const {
    const auto s = model.data();
    double k = std::max(.3, s.value("size").toDouble() / 64.0);
    bool compOn = s.value("companion", true).toBool();
    bool buddyOn = s.value("buddy", true).toBool();
    double bk = std::max(.3, buddyScale());
    double unitS = buddyOn ? std::max(k, bk) : k;
    double viewW = std::max(200.0, double(width()));
    double seat1X = std::clamp(64.0 * k, 46.0 * k, viewW - 46.0 * k);
    if (compOn && buddyOn)
        return QPointF(seat1X + 60.0 * unitS, double(height()) - std::max(18.0 * unitS, 16.0));
    return QPointF(seat1X + ((buddyOn || compOn) ? 33.0 : 30.0) * unitS,
                   double(height()) - std::max(24.0 * unitS, 20.0));
}
/** @brief Independent scale factor for the desk cat and its boutique studio PC. */
double Overlay::buddyScale() const {
    const auto s = model.data();
    double buddySize = s.contains("buddySize") ? s.value("buddySize").toDouble()
                                               : s.value("size").toDouble() * .88;
    return buddySize / 64.0;
}
/** @brief Hit-test the workstation bounding box in buddy-local coordinates. */
bool Overlay::hitBuddyDesk(QPointF pt) const {
    double bk = std::max(.3, buddyScale());
    QPointF loc = (pt - motion.buddyDesk) / bk;
    return loc.x() >= -86.0 && loc.x() <= 32.0 && loc.y() >= -48.0 && loc.y() <= 26.0;
}
/** @brief Hit-test active koi ponds (topmost first), returning index 0..kMaxPonds-1 or -1. */
int Overlay::hitKoiPond(QPointF pt) const {
    for (int pi = Motion::kMaxPonds - 1; pi >= 0; --pi) {
        const KoiPond &pd = motion.pondAt(pi);
        if (!pd.active)
            continue;
        double rx = pd.rx * pd.scale + 14.0;
        double ry = pd.ry * pd.scale + 14.0;
        double dx = (pt.x() - pd.pos.x()) / std::max(1.0, rx);
        double dy = (pt.y() - pd.pos.y()) / std::max(1.0, ry);
        if (dx * dx + dy * dy <= 1.0)
            return pi;
    }
    return -1;
}
/** @brief Hit-test resting/wobbling window-edge props, returning index 0..kMaxShelfProps-1 or -1. */
int Overlay::hitShelfProp(QPointF pt) const {
    int best = -1;
    double bestD = 1e9;
    for (int i = 0; i < Motion::kMaxShelfProps; ++i) {
        const ShelfProp &sp = motion.shelfProps[i];
        if (!sp.active || (sp.state != ShelfProp::State::resting && sp.state != ShelfProp::State::wobbling))
            continue;
        double r = std::max(22.0, 20.0 * sp.scale);
        QPointF center(sp.pos.x(), sp.pos.y() - 14.0 * sp.scale);
        double d = QLineF(pt, center).length();
        if (d <= r && d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}
/** @brief True when either Alt key is currently held on any connected keyboard. */
bool Overlay::altHeld() const {
    for (const auto &st : kbdStates)
        if (st.altL || st.altR)
            return true;
    return false;
}
/** @brief React to clicks and scrolling without grabbing the device. */
void Overlay::mouse(QFile *device) {
    input_event e[64];
    auto bytes = ::read(device->handle(), e, sizeof e);
    if (bytes < 0 && errno == EAGAIN)
        return;
    if (bytes <= 0) {
        qCritical("event=mouse_disconnected");
        QCoreApplication::exit(1);
        return;
    }
    if (!model.active())
        return;
    if (timer.interval() != 16)
        timer.start(16);
    bool inMovie = model.data().value("movieMode").toBool() || motion.fullscreenActive;
    for (int i = 0; i < int(bytes / sizeof(input_event)); ++i) {
        auto ev = e[i];
        if (ev.type == EV_REL) {
            dirty = true;
            if (ev.code == REL_X)
                rawRelX += ev.value;
            else if (ev.code == REL_Y)
                rawRelY += ev.value;
            if (now() - lastQuery >= .012)
                query();
            if (ev.code == REL_WHEEL && !inMovie) {
                bool buddyOn = model.data().value("buddy", true).toBool();
                bool compOn = model.data().value("companion", true).toBool();
                double kMain = std::clamp(model.data().value("size", 64.0).toDouble(), 24.0, 140.0) / 64.0;
                double kComp = std::clamp(model.data().value("companionSize", model.data().value("size", 64.0)).toDouble(),
                                          24.0, 140.0) / 64.0;
                double bk = buddyScale();
                int deltaCat = ev.value > 0 ? 4 : -4;
                if (altHeld()) {
                    // Check window props and all cats first by closest distance so resizing works even over a pond.
                    enum class TargetKind { none, shelfProp, shelfCat, extraFloor, mainCat, compCat, buddyCat, pond };
                    TargetKind bestKind = TargetKind::none;
                    int bestIdx = -1;
                    double bestD = 1e9;
                    int hp = hitShelfProp(motion.pos);
                    if (hp >= 0) {
                        const ShelfProp &sp = motion.shelfProps[hp];
                        double d = QLineF(motion.pos, QPointF(sp.pos.x(), sp.pos.y() - 14.0 * sp.scale)).length();
                        if (d < bestD) {
                            bestD = d;
                            bestKind = TargetKind::shelfProp;
                            bestIdx = hp;
                        }
                    }
                    for (int si = 0; si < Motion::kMaxShelfCats; ++si) {
                        const ShelfCat &sc = motion.shelfCats[si];
                        if (!sc.active)
                            continue;
                        double sk = sc.sizePx / 64.0;
                        QPointF vis(sc.pos.x(), sc.pos.y() - 18.0 * sk);
                        double r = std::max(28.0, 34.0 * sk);
                        double d = QLineF(motion.pos, vis).length();
                        if (d <= r && d < bestD) {
                            bestD = d;
                            bestKind = TargetKind::shelfCat;
                            bestIdx = si;
                        }
                    }
                    for (int ei = 0; ei < Motion::kMaxExtraCats; ++ei) {
                        const ExtraFloorCat &ec = motion.extraFloorCats[ei];
                        if (!ec.active)
                            continue;
                        double ek = ec.sizePx / 64.0;
                        QPointF vis(ec.pos.x(), ec.pos.y() - 24.0 * ek);
                        double r = std::max(40.0, 44.0 * ek);
                        double d = QLineF(motion.pos, vis).length();
                        if (d <= r && d < bestD) {
                            bestD = d;
                            bestKind = TargetKind::extraFloor;
                            bestIdx = ei;
                        }
                    }
                    if (motion.catReady) {
                        QPointF vis(motion.catPos.x(), motion.catPos.y() - 24.0 * kMain);
                        double r = std::max(42.0, 46.0 * kMain);
                        double d = QLineF(motion.pos, vis).length();
                        if (d <= r && d < bestD) {
                            bestD = d;
                            bestKind = TargetKind::mainCat;
                        }
                    }
                    if (compOn && motion.cat2Ready) {
                        QPointF vis(motion.cat2Pos.x(), motion.cat2Pos.y() - 24.0 * kComp);
                        double r = std::max(42.0, 46.0 * kComp);
                        double d = QLineF(motion.pos, vis).length();
                        if (d <= r && d < bestD) {
                            bestD = d;
                            bestKind = TargetKind::compCat;
                        }
                    }
                    if (buddyOn && motion.buddyReady) {
                        QPointF vis(motion.buddyPos.x(), motion.buddyPos.y() - 24.0 * bk);
                        double r = std::max(44.0, 46.0 * bk);
                        double d = QLineF(motion.pos, vis).length();
                        bool deskHit = hitBuddyDesk(motion.pos);
                        if ((d <= r || deskHit) && (deskHit ? std::min(d, 42.0) : d) < bestD) {
                            bestD = deskHit ? std::min(d, 42.0) : d;
                            bestKind = TargetKind::buddyCat;
                        }
                    }
                    if (bestKind == TargetKind::none) {
                        int hitPondIdx = hitKoiPond(motion.pos);
                        if (hitPondIdx >= 0) {
                            bestKind = TargetKind::pond;
                            bestIdx = hitPondIdx;
                        }
                    }
                    double tNow = now();
                    switch (bestKind) {
                    case TargetKind::shelfProp: {
                        int curPct = model.data().value("shelfPropSize", 100).toInt();
                        int nextPct = std::clamp(curPct + (ev.value > 0 ? 10 : -10), 50, 200);
                        model.set("shelfPropSize", nextPct);
                        motion.shelfPropResizeAt = tNow;
                        motion.shelfPropResizePct = nextPct;
                        motion.shelfPropResizePos = motion.shelfProps[bestIdx].pos;
                        continue;
                    }
                    case TargetKind::shelfCat: {
                        ShelfCat &sc = motion.shelfCats[bestIdx];
                        int nextSz = std::clamp(int(std::lround(sc.sizePx)) + deltaCat, 24, 100);
                        if (sc.extraIdx >= 0)
                            model.updateExtraCat(sc.extraIdx, QStringLiteral("size"), nextSz);
                        else
                            model.set(QString("shelfSize%1").arg(bestIdx), nextSz);
                        sc.sizePx = nextSz;
                        sc.resizeAt = tNow;
                        continue;
                    }
                    case TargetKind::extraFloor: {
                        ExtraFloorCat &ec = motion.extraFloorCats[bestIdx];
                        int nextSz = std::clamp(int(std::lround(ec.sizePx)) + deltaCat, 24, 140);
                        model.updateExtraCat(ec.extraIdx, QStringLiteral("size"), nextSz);
                        ec.sizePx = nextSz;
                        ec.resizeAt = tNow;
                        continue;
                    }
                    case TargetKind::mainCat: {
                        int curSz = int(std::lround(kMain * 64.0));
                        int nextSz = std::clamp(curSz + deltaCat, 24, 140);
                        model.set("size", nextSz);
                        motion.catResizePx = nextSz;
                        motion.catResizeAt = tNow;
                        continue;
                    }
                    case TargetKind::compCat: {
                        int curSz = int(std::lround(kComp * 64.0));
                        int nextSz = std::clamp(curSz + deltaCat, 24, 140);
                        model.set("companionSize", nextSz);
                        motion.cat2ResizePx = nextSz;
                        motion.cat2ResizeAt = tNow;
                        continue;
                    }
                    case TargetKind::buddyCat: {
                        int curSz = int(std::lround(bk * 64.0));
                        int nextSz = std::clamp(curSz + deltaCat, 24, 140);
                        model.set("buddySize", nextSz);
                        motion.buddySizePx = nextSz;
                        motion.buddyResizeAt = tNow;
                        continue;
                    }
                    case TargetKind::pond: {
                        int curPct = model.data().value(pondKeySize(bestIdx), 100).toInt();
                        int nextPct = std::clamp(curPct + (ev.value > 0 ? 10 : -10), 50, 180);
                        model.set(pondKeySize(bestIdx), nextPct);
                        motion.pondAt(bestIdx).scale = nextPct * .01;
                        motion.pondResizeAt = tNow;
                        motion.pondResizeIdx = bestIdx;
                        motion.pondResizePct = nextPct;
                        continue;
                    }
                    case TargetKind::none:
                        break;
                    }
                }
                int curBuddyMode = model.data().value("buddyMode").toInt();
                if (curBuddyMode == 0 && model.data().value("buddyPlay").toBool())
                    curBuddyMode = 2;
                bool anyFollow = !model.data().value("freeRoam").toBool() ||
                                 (compOn && !model.data().value("companionFreeRoam", false).toBool()) ||
                                 (buddyOn && curBuddyMode == 1);
                if (!anyFollow) {
                    for (const auto &ec : motion.extraFloorCats) {
                        if (ec.active && !ec.freeRoam) {
                            anyFollow = true;
                            break;
                        }
                    }
                }
                if (anyFollow) {
                    motion.roll = now();
                    play("roll");
                }
            }
        }
        if (ev.type != EV_KEY || (ev.code != BTN_LEFT && ev.code != BTN_RIGHT && ev.code != BTN_MIDDLE))
            continue;
        if (ev.code == BTN_LEFT)
            motion.leftDown = ev.value != 0;
        else if (ev.code == BTN_RIGHT)
            motion.rightDown = ev.value != 0;
        else
            motion.middleDown = ev.value != 0;
        motion.held = motion.leftDown || motion.rightDown || motion.middleDown;
        motion.right = ev.code == BTN_RIGHT;
        bool skipClickEffect = false;
        if (ev.code == BTN_RIGHT && ev.value == 1) {
            double t = now();
            double k = model.data().value("size").toDouble() / 64.0;
            double ck = std::clamp(model.data().value("companionSize", model.data().value("size", 64.0)).toDouble(),
                                   24.0, 140.0) / 64.0;
            double bk = buddyScale();
            bool compOn = model.data().value("companion", true).toBool();
            bool buddyOn = model.data().value("buddy", true).toBool();
            QPointF catVis(motion.catPos.x(), motion.catPos.y() - 24.0 * k);
            double catR = std::max(46.0, 48.0 * k);
            double dCat = motion.catReady ? QLineF(motion.pos, catVis).length() : 1e9;
            bool hitCat = dCat <= catR;
            QPointF cat2Vis(motion.cat2Pos.x(), motion.cat2Pos.y() - 24.0 * ck);
            double cat2R = std::max(46.0, 48.0 * ck);
            double dCat2 = (compOn && motion.cat2Ready) ? QLineF(motion.pos, cat2Vis).length() : 1e9;
            bool hitCat2 = dCat2 <= cat2R;
            QPointF buddyVis(motion.buddyPos.x(), motion.buddyPos.y() - 24.0 * bk);
            double buddyR = std::max(44.0, 46.0 * bk);
            double dBuddy = (buddyOn && motion.buddyReady) ? QLineF(motion.pos, buddyVis).length() : 1e9;
            bool hitBuddy = dBuddy <= buddyR;
            int closest = -1; // 0=cat, 1=cat2, 2=buddy, 10+i=extraFloor[i]
            double bestD = 1e9;
            if (hitCat && dCat < bestD) {
                bestD = dCat;
                closest = 0;
            }
            if (hitCat2 && dCat2 < bestD) {
                bestD = dCat2;
                closest = 1;
            }
            if (hitBuddy && dBuddy < bestD) {
                bestD = dBuddy;
                closest = 2;
            }
            for (int ei = 0; ei < Motion::kMaxExtraCats; ++ei) {
                const ExtraFloorCat &ec = motion.extraFloorCats[ei];
                if (!ec.active)
                    continue;
                double ek = ec.sizePx / 64.0;
                QPointF vis(ec.pos.x(), ec.pos.y() - 24.0 * ek);
                double er = std::max(42.0, 46.0 * ek);
                double de = QLineF(motion.pos, vis).length();
                if (de <= er && de < bestD) {
                    bestD = de;
                    closest = 10 + ei;
                }
            }
            if (inMovie) {
                if (model.data().value("movieMode").toBool() && closest >= 0)
                    model.set("movieMode", false);
                skipClickEffect = true;
            } else if (closest >= 10) {
                ExtraFloorCat &ec = motion.extraFloorCats[closest - 10];
                bool nextFree = !ec.freeRoam;
                model.updateExtraCat(ec.extraIdx, QStringLiteral("role"),
                                     nextFree ? QStringLiteral("roam") : QStringLiteral("follow"));
                if (nextFree && !model.data().value("yarn").toBool())
                    model.set("yarn", true);
                ec.freeRoam = nextFree;
                ec.bannerAt = t;
                ec.bannerFree = nextFree;
                model.speak();
                skipClickEffect = true;
            } else if (closest == 2) {
                int curMode = model.data().value("buddyMode").toInt();
                if (curMode == 0 && model.data().value("buddyPlay").toBool())
                    curMode = 2;
                int nextMode = (curMode + 1) % 3; // 0=desk -> 1=follow mouse -> 2=play -> 0=desk
                model.set("buddyMode", nextMode);
                model.set("buddyPlay", nextMode == 2);
                if (nextMode == 2 && !model.data().value("yarn").toBool())
                    model.set("yarn", true);
                motion.buddyBannerAt = t;
                motion.buddyBannerMode = nextMode;
                motion.buddyBannerPlay = (nextMode == 2);
                model.speak();
                skipClickEffect = true;
            } else if (closest == 1) {
                bool nextFree = !model.data().value("companionFreeRoam", false).toBool();
                model.set("companionFreeRoam", nextFree);
                if (nextFree && !model.data().value("yarn").toBool())
                    model.set("yarn", true);
                motion.cat2BannerAt = t;
                motion.cat2BannerFree = nextFree;
                model.speak();
                skipClickEffect = true;
            } else if (closest == 0) {
                bool nextFree = !model.data().value("freeRoam").toBool();
                model.set("freeRoam", nextFree);
                if (nextFree && !model.data().value("yarn").toBool())
                    model.set("yarn", true);
                motion.modeBannerAt = t;
                motion.modeBannerFree = nextFree;
                model.speak();
                skipClickEffect = true;
            }
        }
        if (ev.code == BTN_LEFT) {
            bool yarnOn = model.data().value("yarn").toBool();
            if (ev.value == 1 && !inMovie) {
                int hitIdx = -1;
                double bestD = 1e9;
                if (yarnOn) {
                    for (int bi = 0; bi < motion.activeBalls(); ++bi) {
                        QPointF bp = motion.ballPos(bi);
                        double bz = motion.ballHeight(bi);
                        QPointF ballVis(bp.x(), bp.y() - bz * .9075);
                        double grabR = 14.0 * (1.0 + std::clamp(bz * .0022, 0.0, .35)) + 14.0;
                        double d = QLineF(motion.pos, ballVis).length();
                        if (d < grabR && d < bestD) {
                            bestD = d;
                            hitIdx = bi;
                        }
                    }
                }
                if (hitIdx >= 0) {
                    grabbedBallIdx = hitIdx;
                    motion.ballGrabbedRef(hitIdx) = true;
                    throwVel = {};
                    lastBallDragPos = motion.pos;
                    lastBallDragT = now();
                } else {
                    double bk = buddyScale();
                    bool buddyOn = model.data().value("buddy", true).toBool();
                    QPointF buddyVis(motion.buddyPos.x(), motion.buddyPos.y() - 24.0 * bk);
                    double buddyR = std::max(44.0, 46.0 * bk);
                    double dBuddy = (buddyOn && motion.buddyReady) ? QLineF(motion.pos, buddyVis).length() : 1e9;
                    bool hitBuddy = dBuddy <= buddyR;
                    bool hitDesk = buddyOn && motion.buddyReady &&
                                   (hitBuddyDesk(motion.pos) || (motion.buddyAtDesk && hitBuddy));
                    if (hitDesk) {
                        deskPressPending = true;
                        deskPressPos = motion.pos;
                        deskDragOffset = motion.pos - motion.buddyDesk;
                    } else if (int pi = hitKoiPond(motion.pos); pi >= 0) {
                        pondPressPending = true;
                        pondPressIdx = pi;
                        pondPressPos = motion.pos;
                        pondDragOffset = motion.pos - motion.pondAt(pi).pos;
                    }
                }
            } else if (ev.value == 0) {
                deskPressPending = false;
                pondPressPending = false;
                pondPressIdx = -1;
                if (motion.draggingDesk) {
                    motion.draggingDesk = false;
                    double w = std::max(1.0, double(width()));
                    double h = std::max(1.0, double(height()));
                    double pctX = std::round(std::clamp(motion.buddyDesk.x() / w * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    double pctY = std::round(std::clamp(motion.buddyDesk.y() / h * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    model.set("buddyX", pctX);
                    model.set("buddyY", pctY);
                }
                if (motion.draggingPondIdx >= 0) {
                    int pi = motion.draggingPondIdx;
                    motion.draggingPondIdx = -1;
                    motion.draggingPond = false;
                    double w = std::max(1.0, double(width()));
                    double h = std::max(1.0, double(height()));
                    const KoiPond &pd = motion.pondAt(pi);
                    double pctX = std::round(std::clamp(pd.pos.x() / w * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    double pctY = std::round(std::clamp(pd.pos.y() / h * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    model.set(pondKeyX(pi), pctX);
                    model.set(pondKeyY(pi), pctY);
                }
                if (grabbedBallIdx >= 0) {
                    int idx = grabbedBallIdx;
                    double sp = std::hypot(throwVel.x(), throwVel.y());
                    if (sp > 1850.0)
                        throwVel *= 1850.0 / sp;
                    motion.ballVelRef(idx) = throwVel;
                    motion.ballVertVelRef(idx) = std::clamp(std::hypot(throwVel.x(), throwVel.y()) * .34, 150.0, 540.0);
                    motion.ballThrownTimeRef(idx) = now();
                    motion.ballGrabbedRef(idx) = false;
                    grabbedBallIdx = -1;
                }
            }
        }
        if (ev.value && !skipClickEffect && !inMovie) {
            motion.clickButton = ev.code == BTN_RIGHT ? 1 : (ev.code == BTN_MIDDLE ? 2 : 0);
            motion.clickSeq++;
            if (now() - motion.tap < .28)
                model.speak();
            else
                play(motion.right ? "tap2" : "tap");
            motion.tap = now();
        }
    }
}
/** @brief Ephemeral typing pulse and ? / ! reactions without storing or logging any keystrokes. */
void Overlay::keyboard(QFile *device) {
    input_event e[64];
    auto bytes = ::read(device->handle(), e, sizeof e);
    if (bytes < 0 && errno == EAGAIN)
        return;
    if (bytes <= 0) {
        if (auto *n = qobject_cast<QSocketNotifier *>(sender()))
            n->setEnabled(false);
        return;
    }
    auto &st = kbdStates[device->handle()];
    for (int i = 0; i < int(bytes / sizeof(input_event)); ++i) {
        const auto &ev = e[i];
        if (ev.type != EV_KEY)
            continue;
        switch (ev.code) {
        case KEY_LEFTSHIFT:
            st.shiftL = ev.value != 0;
            continue;
        case KEY_RIGHTSHIFT:
            st.shiftR = ev.value != 0;
            continue;
        case KEY_LEFTCTRL:
            st.ctrlL = ev.value != 0;
            continue;
        case KEY_RIGHTCTRL:
            st.ctrlR = ev.value != 0;
            continue;
        case KEY_LEFTALT:
            st.altL = ev.value != 0;
            continue;
        case KEY_RIGHTALT:
            st.altR = ev.value != 0;
            continue;
        case KEY_LEFTMETA:
            st.metaL = ev.value != 0;
            continue;
        case KEY_RIGHTMETA:
            st.metaR = ev.value != 0;
            continue;
        default:
            break;
        }
        if (!model.active() || motion.movieActive || ev.value != 1 || st.hasMod())
            continue;
        double t = now();
        if (motion.typedAt < 0 || t - motion.typedAt >= 2.5)
            motion.typeStartAt = t;
        motion.typedAt = t;
        motion.typeBeat = !motion.typeBeat;
        motion.typeKey = (motion.typeKey + 1 + (ev.code % 7)) % 20;
        if (st.shift() && ev.code == KEY_SLASH) {
            motion.questionAt = t;
            motion.questionSide = !motion.questionSide;
        } else if (st.shift() && ev.code == KEY_1) {
            motion.exclaimAt = t;
        }
        if (timer.interval() != 16)
            timer.start(16);
    }
}
/** @brief Load effects only after sound has been enabled. */
void Overlay::play(QString name) {
    float volume = model.data().value("volume").toFloat() / 100;
    if (!volume || now() - lastSound < .07)
        return;
    lastSound = now();
    if (!sounds.contains(name)) {
        auto sound = new QSoundEffect(this);
        sounds[name] = sound;
        sound->setSource(QUrl("qrc:/" + name + ".wav"));
        sound->setVolume(volume);
    }
    sounds[name]->play();
}
/** @brief Lock/tug the compositor cursor into the cat's hug pocket over async IPC.
 * Hyprland drops cursor.move requests if the socket closes before sending a reply,
 * so tugIpc stays open until readyRead/disconnected finishes cleanly.
 */
void Overlay::tugCursor(QPointF target) {
    if (tugPending || socketPath.isEmpty() || !model.active())
        return;
    int tx = std::clamp(int(std::lround(target.x())), 1, std::max(1, width() - 2));
    int ty = std::clamp(int(std::lround(target.y())), 1, std::max(1, height() - 2));
    tugCmd = "/eval hl.dispatch(hl.dsp.cursor.move({ x = " + QByteArray::number(tx) +
             ", y = " + QByteArray::number(ty) + " }))";
    tugPending = true;
    tugIpc.connectToServer(socketPath);
}
/** @brief Damage only the previous and current sprite bounds. */
void Overlay::tick() {
    query();
    if (!motion.ready)
        return;
    double t = now();
    auto settings = model.data();
    bool inMovie = settings.value("movieMode").toBool() || motion.fullscreenActive;
    motion.movieActive = inMovie;
    bool wantReplace = isExposed() && settings.value("replace").toBool() && !inMovie;
    if (wantReplace)
        setReplacement(true);
    else if (replacing && inMovie)
        setReplacement(false);
    if (replacing && t - heartbeat > .5 && (!pending || t - lastQuery < .5)) {
        guard.write("alive\n");
        heartbeat = t;
    }
    bool yarn = settings.value("yarn").toBool();
    double dt = frame > 0 ? std::min(.04, std::max(.001, t - frame)) : 1.0 / 60.0;
    motion.handDelta = QPointF(rawRelX, rawRelY);
    double rawHandSpd = std::hypot(rawRelX, rawRelY) / dt;
    rawRelX = 0;
    rawRelY = 0;
    smoothHandSpeed += (rawHandSpd - smoothHandSpeed) * (1 - std::exp(-14.0 * dt));
    if (rawHandSpd > smoothHandSpeed)
        smoothHandSpeed = rawHandSpd;
    motion.handSpeed = smoothHandSpeed;
    motion.hasHandSpeed = true;
    if (inMovie) {
        grabbedBallIdx = -1;
        motion.grabbed = false;
        motion.ball2.grabbed = false;
        deskPressPending = false;
        motion.draggingDesk = false;
        pondPressPending = false;
        pondPressIdx = -1;
        motion.draggingPond = false;
        motion.draggingPondIdx = -1;
    }
    if (!inMovie && yarn && grabbedBallIdx >= 0) {
        QPointF &bpos = motion.ballPosRef(grabbedBallIdx);
        double &bz = motion.ballHeightRef(grabbedBallIdx);
        bpos = motion.pos;
        bz += (18.0 - bz) * (1.0 - std::exp(-18.0 * dt));
        motion.ballVertVelRef(grabbedBallIdx) = 0;
        if (lastBallDragT >= 0 && t - lastBallDragT > .001) {
            double ddt = std::max(.004, t - lastBallDragT);
            QPointF instVel = (motion.pos - lastBallDragPos) / ddt;
            throwVel += (instVel - throwVel) * .45;
        }
        lastBallDragPos = motion.pos;
        lastBallDragT = t;
    }
    if (!inMovie && yarn)
        motion.bounceBalls({double(width()), double(height())}, dt);
    auto clampPond = [&](QPointF raw, const KoiPond &pd) {
        double padX = pd.rx * pd.scale + 26.0;
        double padY = pd.ry * pd.scale + 36.0;
        double minX = std::min(width() * .5, padX);
        double maxX = std::max(minX, width() - padX);
        double minY = std::min(height() * .5, padY);
        double maxY = std::max(minY, height() - padY);
        return QPointF(std::clamp(raw.x(), minX, maxX), std::clamp(raw.y(), minY, maxY));
    };
    bool pondEnabled = settings.value("pondEnabled", true).toBool();
    int desiredPonds = (!inMovie && pondEnabled)
                           ? std::clamp(settings.value("pondCount", 1).toInt(), 1, Motion::kMaxPonds)
                           : 0;
    if (!inMovie && pondEnabled && motion.leftDown && pondPressPending && pondPressIdx >= 0 &&
        pondPressIdx < desiredPonds && motion.draggingPondIdx < 0 &&
        QLineF(motion.pos, pondPressPos).length() >= 8.0) {
        motion.draggingPondIdx = pondPressIdx;
        motion.draggingPond = true;
    } else if (!motion.leftDown || inMovie || !pondEnabled) {
        pondPressPending = false;
        pondPressIdx = -1;
        motion.draggingPondIdx = -1;
        motion.draggingPond = false;
    }
    for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
        KoiPond &pd = motion.pondAt(pi);
        if (pi < desiredPonds) {
            double sc = std::clamp(settings.value(pondKeySize(pi), 100).toDouble() * .01, .5, 1.8);
            pd.persistent = true;
            pd.scale = sc;
            if (!pd.active) {
                QPointF init(width() * settings.value(pondKeyX(pi), kPondDefX[pi]).toDouble() * .01,
                             height() * settings.value(pondKeyY(pi), kPondDefY[pi]).toDouble() * .01);
                pd.spawn(clampPond(init, pd), t, sc);
            }
            if (motion.draggingPondIdx == pi) {
                pd.pos = clampPond(motion.pos - pondDragOffset, pd);
            } else {
                QPointF cfg(width() * settings.value(pondKeyX(pi), kPondDefX[pi]).toDouble() * .01,
                            height() * settings.value(pondKeyY(pi), kPondDefY[pi]).toDouble() * .01);
                pd.pos = clampPond(cfg, pd);
            }
        } else {
            pd.active = false;
        }
    }
    ShelfStep sStep = stepShelf(motion, settings, t, size());
    CatStep step = stepCat(motion, settings, t, size());
    ExtraFloorStep efStep = stepExtraFloorCats(motion, settings, t, size());
    bool compOn = settings.value("companion", true).toBool();
    bool buddyOn = settings.value("buddy", true).toBool();
    double bScale = buddyScale();
    double buddySize = bScale * 64.0;
    motion.buddySizePx = int(std::lround(buddySize));
    if (!inMovie && buddyOn && motion.buddyReady && motion.leftDown) {
        if (deskPressPending && !motion.draggingDesk && QLineF(motion.pos, deskPressPos).length() >= 8.0) {
            motion.draggingDesk = true;
        }
        if (motion.draggingDesk)
            motion.buddyDesk = motion.pos - deskDragOffset;
    } else {
        deskPressPending = false;
        motion.draggingDesk = false;
    }
    int mainWrestle = step.ballWrestling ? step.holdBallIdx : -1;
    BuddyStep c2Step{};
    if (compOn)
        c2Step = stepCompanion(motion, settings, t, size(), mainWrestle, -1);
    int compWrestle = c2Step.ballWrestling ? c2Step.holdBallIdx : -1;
    BuddyStep bStep{};
    if (buddyOn)
        bStep = stepBuddy(motion, settings, t, size(), mainWrestle, compWrestle);
    int heldByCat = (step.holdBall && step.holdBallIdx >= 0) ? step.holdBallIdx : -1;
    int heldByComp = (c2Step.holdBall && c2Step.holdBallIdx >= 0) ? c2Step.holdBallIdx : -1;
    int heldByBuddy = (bStep.holdBall && bStep.holdBallIdx >= 0) ? bStep.holdBallIdx : -1;
    auto holdBallAt = [&](int idx, QPointF hp) {
        if (idx < 0 || idx >= motion.activeBalls() || motion.ballGrabbed(idx))
            return;
        QPointF &bp = motion.ballPosRef(idx);
        double &bz = motion.ballHeightRef(idx);
        bp += (hp - bp) * (1.0 - std::exp(-16.0 * dt));
        motion.ballVelRef(idx) = {};
        bz += (4.0 - bz) * (1.0 - std::exp(-14.0 * dt));
        motion.ballVertVelRef(idx) = 0;
    };
    if (!inMovie && yarn && heldByCat >= 0)
        holdBallAt(heldByCat, step.holdBallPos);
    if (!inMovie && yarn && heldByComp >= 0 && heldByComp != heldByCat)
        holdBallAt(heldByComp, c2Step.holdBallPos);
    if (!inMovie && yarn && heldByBuddy >= 0 && heldByBuddy != heldByCat && heldByBuddy != heldByComp)
        holdBallAt(heldByBuddy, bStep.holdBallPos);
    if (!inMovie && yarn && !motion.bellyPlaying && smoothHandSpeed > 380.0 && !motion.handDelta.isNull()) {
        for (int i = 0; i < motion.activeBalls(); ++i) {
            if (motion.ballGrabbed(i) || i == heldByCat || i == heldByComp || i == heldByBuddy ||
                motion.ballHeight(i) >= 24.0)
                continue;
            if (QLineF(motion.pos, motion.ballPos(i)).length() < 22.0) {
                double hl = std::max(1e-4, std::hypot(motion.handDelta.x(), motion.handDelta.y()));
                double pushSpd = std::clamp(smoothHandSpeed * .55, 220.0, 850.0);
                motion.ballVelRef(i) = motion.handDelta / hl * pushSpd;
                motion.ballVertVelRef(i) = std::max(motion.ballVertVel(i), 110.0);
                motion.ballThrownTimeRef(i) = t;
            }
        }
    }
    if (step.playPurr)
        play("purr");
    if (step.playBite || step.playFightSwat || step.pondSplash || c2Step.pondSplash || bStep.pondSplash ||
        sStep.propShoved || sStep.propBounced)
        play("tap");
    if (step.tugCursor && !motion.held && model.active()) {
        wasTugging = true;
        double d = std::hypot(step.tugTarget.x() - motion.pos.x(), step.tugTarget.y() - motion.pos.y());
        if (d >= .6 || !motion.handDelta.isNull()) {
            tugCursor(step.tugTarget);
            motion.pos = step.tugTarget;
        }
    } else if (wasTugging) {
        wasTugging = false;
        tugIpc.abort();
        tugPending = false;
        dirty = true;
        query();
    }
    auto applyBat = [&](int ballIdx, int style, QPointF dir) {
        if (ballIdx < 0 || ballIdx >= motion.activeBalls() || motion.ballGrabbed(ballIdx))
            return;
        auto *rng = QRandomGenerator::global();
        QPointF &bvel = motion.ballVelRef(ballIdx);
        double &bvz = motion.ballVertVelRef(ballIdx);
        if (style == 1) {
            double kick = 170 + rng->bounded(120);
            bvel = QPointF(dir.x() * kick + (rng->generateDouble() - .5) * 90,
                           dir.y() * kick + (rng->generateDouble() - .5) * 90);
            bvz = 35 + rng->bounded(50);
        } else if (style == 3) {
            double kick = 460 + rng->bounded(220);
            bvel = dir * kick;
            bvz = 200 + rng->bounded(140);
        } else {
            double kick = 440 + rng->bounded(220);
            bvel = QPointF(dir.x() * kick + (rng->generateDouble() - .5) * 160,
                           dir.y() * kick + (rng->generateDouble() - .5) * 160);
            bvz = 220 + rng->bounded(140);
        }
        play("tap");
    };
    if (!inMovie && step.batYarn && yarn)
        applyBat(step.batBallIdx, step.batStyle, step.batDir);
    if (!inMovie && c2Step.batYarn && yarn && !(step.batYarn && c2Step.batBallIdx == step.batBallIdx))
        applyBat(c2Step.batBallIdx, c2Step.batStyle, c2Step.batDir);
    if (!inMovie && bStep.batYarn && yarn && !(step.batYarn && bStep.batBallIdx == step.batBallIdx) &&
        !(c2Step.batYarn && bStep.batBallIdx == c2Step.batBallIdx))
        applyBat(bStep.batBallIdx, bStep.batStyle, bStep.batDir);
    if (!inMovie && efStep.batYarn && yarn && !(step.batYarn && efStep.batBallIdx == step.batBallIdx) &&
        !(c2Step.batYarn && efStep.batBallIdx == c2Step.batBallIdx) &&
        !(bStep.batYarn && efStep.batBallIdx == bStep.batBallIdx))
        applyBat(efStep.batBallIdx, efStep.batStyle, efStep.batDir);
    frame = t;
    bool anyActive = step.active || c2Step.active || bStep.active || sStep.active || efStep.active;
    bool anyPondActive = motion.activePondCount() > 0;
    bool allSleepOrIdle = step.asleep && (!compOn || c2Step.asleep) && !bStep.active && !sStep.active && !efStep.active;
    int interval = inMovie ? (anyActive ? 16 : 33)
                           : (allSleepOrIdle ? 66 : ((anyActive || yarn || anyPondActive) ? 16 : 33));
    if (timer.interval() != interval)
        timer.start(interval);
    int r = int(std::ceil(std::max(settings.value("size").toDouble() * 2.2 + 56.0, 100.0)));
    double compSize = std::clamp(settings.value("companionSize", settings.value("size", 64.0)).toDouble(),
                                 24.0, 140.0);
    int r2 = int(std::ceil(std::max(compSize * 2.2 + 56.0, 100.0)));
    int brCat = int(std::ceil(std::max(buddySize * 2.2 + 56.0, 100.0)));
    QRect area(motion.catPos.toPoint() - QPoint(r, r), QSize(2 * r, 2 * r));
    if (compOn && motion.cat2Ready)
        area = area.united(QRect(motion.cat2Pos.toPoint() - QPoint(r2, r2), QSize(2 * r2, 2 * r2)));
    if (buddyOn && motion.buddyReady)
        area = area.united(QRect(motion.buddyPos.toPoint() - QPoint(brCat, brCat), QSize(2 * brCat, 2 * brCat)));
    for (int ei = 0; ei < Motion::kMaxExtraCats; ++ei) {
        const ExtraFloorCat &ec = motion.extraFloorCats[ei];
        if (!ec.active)
            continue;
        int er = int(std::ceil(std::max(ec.sizePx * 2.2 + 56.0, 100.0)));
        area = area.united(QRect(ec.pos.toPoint() - QPoint(er, er), QSize(2 * er, 2 * er)));
    }
    if (inMovie) {
        double k = std::max(.3, settings.value("size").toDouble() / 64.0);
        double popScale = buddyOn ? std::max(k, bScale) : k;
        QPointF popPos = moviePopcornPos();
        int px = int(std::ceil(38.0 * popScale + 14.0));
        int pTop = int(std::ceil(52.0 * popScale + 14.0));
        int pBot = int(std::ceil(22.0 * popScale + 14.0));
        area = area.united(QRect(popPos.toPoint() - QPoint(px, pTop), QSize(2 * px, pTop + pBot)));
    } else {
        if (buddyOn && motion.buddyReady) {
            int dLeft = int(std::ceil(112.0 * bScale + 24.0));
            int dRight = int(std::ceil(62.0 * bScale + 24.0));
            int dTop = int(std::ceil(84.0 * bScale + 24.0));
            int dBot = int(std::ceil(50.0 * bScale + 24.0));
            area = area.united(QRect(motion.buddyDesk.toPoint() - QPoint(dLeft, dTop),
                                     QSize(dLeft + dRight, dTop + dBot)));
        }
        if (settings.value("replace").toBool())
            area = area.united(QRect(motion.pos.toPoint() - QPoint(14, 14), QSize(28, 28)));
        if (yarn) {
            for (int i = 0; i < motion.activeBalls(); ++i) {
                QPointF bp = motion.ballPos(i);
                double bz = motion.ballHeight(i);
                int br = int(std::ceil(48.0 + bz * .14));
                QPoint ballVis(int(std::lround(bp.x())), int(std::lround(bp.y() - bz * .9075)));
                area = area.united(QRect(bp.toPoint() - QPoint(34, 34), QSize(68, 68)));
                area = area.united(QRect(ballVis - QPoint(br, br), QSize(2 * br, 2 * br)));
            }
        }
        for (int i = 0; i < 3; ++i) {
            const auto &sp = motion.stalkProp[i];
            if (!sp.active)
                continue;
            int pw = int(std::ceil(85.0 * sp.scale + 26.0));
            int ph = int(std::ceil(95.0 * sp.scale + 26.0));
            area = area.united(QRect(sp.pos.toPoint() - QPoint(pw, ph), QSize(2 * pw, 2 * ph)));
            if (sp.kind == 5) {
                QRect beam(sp.aimFrom.toPoint(), sp.aimTo.toPoint());
                area = area.united(beam.normalized().adjusted(-48, -48, 48, 48));
            }
        }
        for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
            const KoiPond &pd = motion.pondAt(pi);
            if (!pd.active)
                continue;
            int px = int(std::ceil(pd.rx * pd.scale + 76.0));
            int py = int(std::ceil(pd.ry * pd.scale + 80.0));
            area = area.united(QRect(pd.pos.toPoint() - QPoint(px, py), QSize(2 * px, 2 * py)));
        }
        for (int i = 0; i < Motion::kMaxShelfCats; ++i) {
            const ShelfCat &sc = motion.shelfCats[i];
            if (!sc.active)
                continue;
            int sr = int(std::ceil(sc.sizePx * 2.2 + 52.0));
            area = area.united(QRect(sc.pos.toPoint() - QPoint(sr, sr), QSize(2 * sr, 2 * sr)));
        }
        for (int i = 0; i < Motion::kMaxShelfProps; ++i) {
            const ShelfProp &sp = motion.shelfProps[i];
            if (!sp.active)
                continue;
            int pr = int(std::ceil(68.0 * sp.scale + 28.0));
            area = area.united(QRect(sp.pos.toPoint() - QPoint(pr, pr + 10), QSize(2 * pr, 2 * pr + 10)));
        }
        if (motion.shelfPropResizeAt >= 0 && t - motion.shelfPropResizeAt < 1.2)
            area = area.united(QRect(motion.shelfPropResizePos.toPoint() - QPoint(56, 40), QSize(112, 80)));
        if (motion.playFight.lastSwatAt >= 0 && t - motion.playFight.lastSwatAt < 0.35)
            area = area.united(QRect(motion.playFight.swatPopPos.toPoint() - QPoint(46, 46), QSize(92, 92)));
    }
    QRect dirtyRect = previous2.united(previous).united(area).intersected(QRect(QPoint(), size()));
    previous2 = previous;
    previous = area;
    update(dirtyRect);
}
/** @brief Clear stale pixels even when the character moves across the output. */
void Overlay::paintEvent(QPaintEvent *event) {
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(event->rect(), Qt::transparent);
    if (!motion.ready)
        return;
    if (!previous.isEmpty())
        p.setClipRect(previous.intersected(event->rect()));
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    auto s = model.data();
    bool inMovie = s.value("movieMode").toBool() || motion.fullscreenActive;
    bool yarnOn = s.value("yarn").toBool();
    bool compOn = s.value("companion", true).toBool() && motion.cat2Ready;
    bool buddyOn = s.value("buddy", true).toBool() && motion.buddyReady;
    double scale = s.value("size").toDouble() / 64;
    double cScale = std::clamp(s.value("companionSize", s.value("size", 64.0)).toDouble(), 24.0, 140.0) / 64.0;
    double bScale = buddyScale();
    auto drawDot = [&] {
        // Keep the exact click hotspot dot pinned to the real pointer position.
        p.setPen(QPen(Qt::white, 1.4));
        p.setBrush(Qt::black);
        p.drawEllipse(motion.pos, 1.8, 1.8);
    };
    bool dotOnTop = !inMovie && motion.bellyPlaying && s.value("replace").toBool();
    if (!inMovie && s.value("replace").toBool() && !dotOnTop)
        drawDot();

    // Depth-sort desk back, cats, 3D ball, and foreground laptop lid by floor Y.
    struct LayerItem {
        double y;
        int order;
        std::function<void()> draw;
    };
    std::vector<LayerItem> items;
    if (buddyOn) {
        if (!inMovie) {
            double deskBackY = motion.buddyAtDesk ? (motion.buddyPos.y() - 1.0) : (motion.buddyDesk.y() - 1.0);
            items.push_back({deskBackY, 0, [&] { drawBuddyDeskBack(p, motion, bScale, frame); }});
            items.push_back({motion.buddyDesk.y() + 6.0, 3, [&] { drawBuddyDeskFront(p, motion, bScale, frame); }});
        }
        items.push_back({motion.buddyPos.y(), 1, [&] {
                             p.save();
                             p.translate(motion.buddyPos.x(), motion.buddyPos.y() - 43 * .64 * bScale);
                             p.scale(bScale, bScale);
                             renderBuddy(p, s, motion, frame);
                             p.restore();
                         }});
    }
    if (compOn) {
        items.push_back({motion.cat2Pos.y(), 2, [&] {
                             p.save();
                             p.translate(motion.cat2Pos.x(), motion.cat2Pos.y() - 43 * .64 * cScale);
                             p.scale(cScale, cScale);
                             drawCompanion(p, s, motion, frame);
                             p.restore();
                         }});
    }
    for (int ei = 0; ei < Motion::kMaxExtraCats; ++ei) {
        if (!motion.extraFloorCats[ei].active)
            continue;
        double ek = motion.extraFloorCats[ei].sizePx / 64.0;
        QVariantMap estyle = model.styleForPreset(motion.extraFloorCats[ei].presetIdx);
        items.push_back({motion.extraFloorCats[ei].pos.y(), 2, [&, ei, ek, estyle] {
                             p.save();
                             p.translate(motion.extraFloorCats[ei].pos.x(),
                                         motion.extraFloorCats[ei].pos.y() - 43 * .64 * ek);
                             p.scale(ek, ek);
                             renderExtraFloorCat(p, estyle, motion, ei, frame);
                             p.restore();
                         }});
    }
    if (motion.catReady) {
        items.push_back({motion.catPos.y(), 2, [&] {
                             p.save();
                             p.translate(motion.catPos.x(),
                                         motion.catPos.y() -
                                             (s.value("animal") == "picture" ? 22 : 43 * .64) * scale);
                             p.scale(scale, scale);
                             drawPet(p, s, motion, frame);
                             p.restore();
                         }});
    }
    if (inMovie) {
        double popScale = buddyOn ? std::max(scale, bScale) : scale;
        QPointF popPos = moviePopcornPos();
        double viewW = std::max(200.0, double(width()));
        QPointF seat1(std::clamp(64.0 * scale, 46.0 * scale, viewW - 46.0 * scale),
                      double(height()) - 34.0 * scale);
        double distToSeat = motion.catReady ? QLineF(motion.catPos, seat1).length() : 0.0;
        double popAlpha = std::clamp(1.0 - (distToSeat - 30.0) / 140.0, 0.0, 1.0);
        items.push_back({popPos.y(), 3, [&, popPos, popScale, popAlpha] {
                             drawMoviePopcorn(p, popPos, popScale, frame, popAlpha);
                         }});
    } else {
        for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
            const KoiPond &pd = motion.pondAt(pi);
            if (!pd.active)
                continue;
            bool isDrag = (motion.draggingPondIdx == pi);
            int resPct = (motion.pondResizeIdx == pi && frame - motion.pondResizeAt < 1.1) ? motion.pondResizePct : 0;
            items.push_back({pd.pos.y() - pd.ry * pd.scale - 30.0, -1,
                             [&, pi] { drawKoiPond(p, motion.pondAt(pi), frame); }});
            items.push_back({pd.pos.y() + pd.ry * pd.scale * 1.18 + 14.0, 4,
                             [&, pi, isDrag, resPct] {
                                 drawKoiPondSplashes(p, motion.pondAt(pi), frame, isDrag, resPct);
                             }});
        }
        for (int i = 0; i < 3; ++i) {
            if (!motion.stalkProp[i].active)
                continue;
            if (motion.stalkProp[i].kind == 5)
                items.push_back({1e9, 5, [&, i] { drawStalkProp(p, motion.stalkProp[i], frame); }});
            else
                items.push_back({motion.stalkProp[i].pos.y(), 3,
                                 [&, i] { drawStalkProp(p, motion.stalkProp[i], frame); }});
        }
        if (yarnOn) {
            items.push_back({motion.ball.y(), 2,
                             [&] { drawToyBall(p, motion.ball, motion.speed, motion.ballZ, motion.ballRollX, motion.ballRollY, 0); }});
            if (motion.ball2Ready) {
                items.push_back({motion.ball2.pos.y(), 2, [&] {
                                     drawToyBall(p, motion.ball2.pos, motion.ball2.speed, motion.ball2.z,
                                                 motion.ball2.rollX, motion.ball2.rollY, motion.ball2.style);
                                 }});
            }
        }
        for (int i = 0; i < Motion::kMaxShelfCats; ++i) {
            const ShelfCat &sc = motion.shelfCats[i];
            if (!sc.active)
                continue;
            double sk = std::clamp(sc.sizePx, 24.0, 100.0) / 64.0;
            QVariantMap pOverride = sc.presetIdx >= 0 ? model.styleForPreset(sc.presetIdx) : QVariantMap{};
            items.push_back({sc.pos.y(), 1, [&, i, sk, pOverride] {
                                 p.save();
                                 p.translate(motion.shelfCats[i].pos.x(),
                                             motion.shelfCats[i].pos.y() - 43 * .64 * sk);
                                 p.scale(sk, sk);
                                 renderShelfCat(p, s, motion, i, frame, pOverride);
                                 p.restore();
                             }});
            if (sc.resizeAt >= 0 && frame - sc.resizeAt < 1.1) {
                QPointF badgePos(sc.pos.x(), sc.pos.y() + 14.0);
                QString txt = QString::number(int(std::lround(sc.sizePx))) + " px";
                items.push_back({1e9 + 10.0, 9, [&, badgePos, txt] {
                                     drawFloatingBadge(p, badgePos, txt, QColor("#d97706"), 11);
                                 }});
            }
        }
        for (int i = 0; i < Motion::kMaxShelfProps; ++i) {
            if (!motion.shelfProps[i].active)
                continue;
            int ord = (motion.shelfProps[i].state == ShelfProp::State::resting ||
                       motion.shelfProps[i].state == ShelfProp::State::wobbling)
                          ? 2
                          : 4;
            items.push_back({motion.shelfProps[i].pos.y(), ord,
                             [&, i] { drawShelfProp(p, motion.shelfProps[i], frame); }});
        }
        if (motion.shelfPropResizeAt >= 0 && frame - motion.shelfPropResizeAt < 1.1) {
            QPointF badgePos(motion.shelfPropResizePos.x(), motion.shelfPropResizePos.y() + 14.0);
            QString txt = QString::number(motion.shelfPropResizePct) + "%";
            items.push_back({1e9 + 11.0, 9, [&, badgePos, txt] {
                                 drawFloatingBadge(p, badgePos, txt, QColor("#d97706"), 11);
                             }});
        }
        if (motion.playFight.lastSwatAt >= 0 && frame - motion.playFight.lastSwatAt < 0.30) {
            items.push_back({1e9 + 2.0, 6, [&] { drawPlayFightFX(p, motion, frame); }});
        }
    }
    std::stable_sort(items.begin(), items.end(), [](const LayerItem &a, const LayerItem &b) {
        return a.y != b.y ? a.y < b.y : a.order < b.order;
    });
    for (const auto &it : items)
        it.draw();
    if (dotOnTop)
        drawDot();
}
