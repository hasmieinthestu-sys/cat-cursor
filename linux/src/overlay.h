#pragma once
#include "backend.h"
#include <QElapsedTimer>
#include <QFile>
#include <QLocalSocket>
#include <QProcess>
#include <QRasterWindow>
#include <QSoundEffect>
#include <QTimer>

class Overlay final : public QRasterWindow {
    Backend &model;
    Motion motion;
    QElapsedTimer clock;
    QTimer timer;
    QLocalSocket ipc, events, tugIpc, fsIpc;
    QString socketPath;
    QByteArray tugCmd, fsReply;
    QProcess guard, volumeEvents;
    double heartbeat = -1, lastQuery = -1, volumeChange = -1;
    bool replacing = false;
    void setReplacement(bool enable);
    QHash<QString, QSoundEffect *> sounds;
    QRect previous, previous2;
    double frame = 0, lastSound = -2;
    double rawRelX = 0, rawRelY = 0, smoothHandSpeed = 0;
    QPointF throwVel{}, lastBallDragPos{};
    double lastBallDragT = -1;
    int grabbedBallIdx = -1;
    bool deskPressPending = false;
    QPointF deskPressPos{}, deskDragOffset{};
    bool pondPressPending = false;
    int pondPressIdx = -1;
    QPointF pondPressPos{}, pondDragOffset{};
    bool prevYarn = false, wasActive = true;
    bool dirty = true, pending = false, tugPending = false, wasTugging = false;
    bool fsPending = false, fsQueued = false;
    QByteArray reply;
    struct KbdState {
        bool shiftL = false, shiftR = false;
        bool ctrlL = false, ctrlR = false;
        bool altL = false, altR = false;
        bool metaL = false, metaR = false;
        bool shift() const { return shiftL || shiftR; }
        bool hasMod() const { return ctrlL || ctrlR || altL || altR || metaL || metaR; }
    };
    QHash<int, KbdState> kbdStates;
    void play(QString name);
    double buddyScale() const;
    bool hitBuddyDesk(QPointF pt) const;
    int hitKoiPond(QPointF pt) const;
    int hitShelfProp(QPointF pt) const;
    bool altHeld() const;
    void tugCursor(QPointF target);
    void queryFullscreen();
    QPointF moviePopcornPos() const;
    void tick();
    void mouse(QFile *device);
    void keyboard(QFile *device);
    void query();
    void paintEvent(QPaintEvent *event) override;
    /** @brief Monotonic seconds since startup. */
    double now() const { return clock.elapsed() * .001; }

  public:
    /** @brief Create a noninteractive layer on the primary output. */
    explicit Overlay(Backend &backend);
    /** @brief Release the normal pointer before exiting. */
    ~Overlay() override;
};
