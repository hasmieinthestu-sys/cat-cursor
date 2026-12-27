#include "overlay.h"
#include "draw.h"
#include "rig.h"
#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDir>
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
            if (line.startsWith("openwindow>>"))
                motion.sit = now();
            // A config reload restores the compositor's own cursor settings.
            if (line.startsWith("configreloaded>>") && replacing)
                setReplacement(false);
        }
    });
    events.connectToServer(path + "/.socket2.sock");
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
            if (!wasActive)
                resetCatTiming();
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
            motion.catVel = {};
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
            if (ev.code == REL_WHEEL) {
                bool buddyOn = model.data().value("buddy", true).toBool();
                double bk = buddyScale();
                QPointF buddyVis(motion.buddyPos.x(), motion.buddyPos.y() - 24.0 * bk);
                double buddyR = std::max(44.0, 46.0 * bk);
                double dBuddy = (buddyOn && motion.buddyReady) ? QLineF(motion.pos, buddyVis).length() : 1e9;
                if (altHeld() && buddyOn && motion.buddyReady &&
                    (hitBuddyDesk(motion.pos) || (motion.buddyAtDesk && dBuddy <= buddyR))) {
                    int curSz = int(std::lround(bk * 64.0));
                    int nextSz = std::clamp(curSz + (ev.value > 0 ? 4 : -4), 24, 140);
                    model.set("buddySize", nextSz);
                    motion.buddySizePx = nextSz;
                    motion.buddyResizeAt = now();
                    continue;
                }
                motion.roll = now();
                play("roll");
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
            double bk = buddyScale();
            bool buddyOn = model.data().value("buddy", true).toBool();
            QPointF catVis(motion.catPos.x(), motion.catPos.y() - 24.0 * k);
            double catR = std::max(46.0, 48.0 * k);
            double dCat = motion.catReady ? QLineF(motion.pos, catVis).length() : 1e9;
            bool hitCat = dCat <= catR;
            QPointF buddyVis(motion.buddyPos.x(), motion.buddyPos.y() - 24.0 * bk);
            double buddyR = std::max(44.0, 46.0 * bk);
            double dBuddy = (buddyOn && motion.buddyReady) ? QLineF(motion.pos, buddyVis).length() : 1e9;
            bool hitBuddy = dBuddy <= buddyR;
            if (hitBuddy && (!hitCat || dBuddy < dCat)) {
                bool nextPlay = !model.data().value("buddyPlay").toBool();
                model.set("buddyPlay", nextPlay);
                if (nextPlay && !model.data().value("yarn").toBool())
                    model.set("yarn", true);
                motion.buddyBannerAt = t;
                motion.buddyBannerPlay = nextPlay;
                model.speak();
                skipClickEffect = true;
            } else if (hitCat) {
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
            if (ev.value == 1) {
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
                    }
                }
            } else if (ev.value == 0) {
                deskPressPending = false;
                if (motion.draggingDesk) {
                    motion.draggingDesk = false;
                    double w = std::max(1.0, double(width()));
                    double h = std::max(1.0, double(height()));
                    double pctX = std::round(std::clamp(motion.buddyDesk.x() / w * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    double pctY = std::round(std::clamp(motion.buddyDesk.y() / h * 100.0, 0.0, 100.0) * 10.0) / 10.0;
                    model.set("buddyX", pctX);
                    model.set("buddyY", pctY);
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
        if (ev.value && !skipClickEffect) {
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
        if (!model.active() || ev.value != 1 || st.hasMod())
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
    if (isExposed() && settings.value("replace").toBool())
        setReplacement(true);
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
    if (yarn && grabbedBallIdx >= 0) {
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
    if (yarn)
        motion.bounceBalls({double(width()), double(height())}, dt);
    CatStep step = stepCat(motion, settings, t, size());
    bool buddyOn = settings.value("buddy", true).toBool();
    double bScale = buddyScale();
    double buddySize = bScale * 64.0;
    motion.buddySizePx = int(std::lround(buddySize));
    if (buddyOn && motion.buddyReady && motion.leftDown) {
        if (deskPressPending && !motion.draggingDesk && QLineF(motion.pos, deskPressPos).length() >= 8.0) {
            motion.draggingDesk = true;
        }
        if (motion.draggingDesk)
            motion.buddyDesk = motion.pos - deskDragOffset;
    } else {
        deskPressPending = false;
        motion.draggingDesk = false;
    }
    BuddyStep bStep{};
    if (buddyOn)
        bStep = stepBuddy(motion, settings, t, size(), step.ballWrestling ? step.holdBallIdx : -1);
    int heldByCat = (step.holdBall && step.holdBallIdx >= 0) ? step.holdBallIdx : -1;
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
    if (yarn && heldByCat >= 0)
        holdBallAt(heldByCat, step.holdBallPos);
    if (yarn && heldByBuddy >= 0 && heldByBuddy != heldByCat)
        holdBallAt(heldByBuddy, bStep.holdBallPos);
    if (yarn && !motion.bellyPlaying && smoothHandSpeed > 380.0 && !motion.handDelta.isNull()) {
        for (int i = 0; i < motion.activeBalls(); ++i) {
            if (motion.ballGrabbed(i) || i == heldByCat || i == heldByBuddy || motion.ballHeight(i) >= 24.0)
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
    if (step.playBite || step.pondSplash || bStep.pondSplash)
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
    if (step.batYarn && yarn)
        applyBat(step.batBallIdx, step.batStyle, step.batDir);
    if (bStep.batYarn && yarn && !(step.batYarn && bStep.batBallIdx == step.batBallIdx))
        applyBat(bStep.batBallIdx, bStep.batStyle, bStep.batDir);
    frame = t;
    int interval = (step.asleep && !bStep.active) ? 66 : ((step.active || bStep.active || yarn) ? 16 : 33);
    if (timer.interval() != interval)
        timer.start(interval);
    int r = int(std::ceil(std::max(settings.value("size").toDouble() * 2.2 + 56.0, 100.0)));
    int brCat = int(std::ceil(std::max(buddySize * 2.2 + 56.0, 100.0)));
    QRect area(motion.catPos.toPoint() - QPoint(r, r), QSize(2 * r, 2 * r));
    if (buddyOn && motion.buddyReady) {
        int dLeft = int(std::ceil(106.0 * bScale + 24.0));
        int dRight = int(std::ceil(58.0 * bScale + 24.0));
        int dTop = int(std::ceil(78.0 * bScale + 24.0));
        int dBot = int(std::ceil(44.0 * bScale + 24.0));
        area = area.united(QRect(motion.buddyPos.toPoint() - QPoint(brCat, brCat), QSize(2 * brCat, 2 * brCat)));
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
    for (int i = 0; i < 2; ++i) {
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
    if (motion.pond.active) {
        int px = int(std::ceil(motion.pond.rx * motion.pond.scale + 48.0));
        int py = int(std::ceil(motion.pond.ry * motion.pond.scale + 48.0));
        area = area.united(QRect(motion.pond.pos.toPoint() - QPoint(px, py), QSize(2 * px, 2 * py)));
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
    bool yarnOn = s.value("yarn").toBool();
    bool buddyOn = s.value("buddy", true).toBool() && motion.buddyReady;
    double scale = s.value("size").toDouble() / 64;
    double bScale = buddyScale();
    auto drawDot = [&] {
        // Keep the exact click hotspot dot pinned to the real pointer position.
        p.setPen(QPen(Qt::white, 1.4));
        p.setBrush(Qt::black);
        p.drawEllipse(motion.pos, 1.8, 1.8);
    };
    bool dotOnTop = motion.bellyPlaying && s.value("replace").toBool();
    if (s.value("replace").toBool() && !dotOnTop)
        drawDot();

    // Depth-sort desk back, cats, 3D ball, and foreground laptop lid by floor Y.
    struct LayerItem {
        double y;
        int order;
        std::function<void()> draw;
    };
    std::vector<LayerItem> items;
    if (buddyOn) {
        double deskBackY = motion.buddyAtDesk ? (motion.buddyPos.y() - 1.0) : (motion.buddyDesk.y() - 1.0);
        items.push_back({deskBackY, 0, [&] { drawBuddyDeskBack(p, motion, bScale, frame); }});
        items.push_back({motion.buddyPos.y(), 1, [&] {
                             p.save();
                             p.translate(motion.buddyPos.x(), motion.buddyPos.y() - 43 * .64 * bScale);
                             p.scale(bScale, bScale);
                             renderBuddy(p, s, motion, frame);
                             p.restore();
                         }});
        items.push_back({motion.buddyDesk.y() + 6.0, 3, [&] { drawBuddyDeskFront(p, motion, bScale, frame); }});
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
    if (motion.pond.active) {
        items.push_back({motion.pond.pos.y() - motion.pond.ry - 20.0, -1,
                         [&] { drawKoiPond(p, motion.pond, frame); }});
    }
    for (int i = 0; i < 2; ++i) {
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
    std::stable_sort(items.begin(), items.end(), [](const LayerItem &a, const LayerItem &b) {
        return a.y != b.y ? a.y < b.y : a.order < b.order;
    });
    for (const auto &it : items)
        it.draw();
    if (dotOnTop)
        drawDot();
}
