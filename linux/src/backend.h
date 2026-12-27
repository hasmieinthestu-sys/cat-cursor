#pragma once
#include <QObject>
#include <QPointF>
#include <QSize>
#include <QVariantMap>
#include <array>
#include <vector>

struct StalkProp {
    int kind = 0; // 0=none, 1=bushTree, 2=cupboard, 3=retroTv, 4=cardboard, 5=aimDot, 6=cactusPot
    QPointF pos{};
    QPointF aimFrom{};
    QPointF aimTo{};
    double bornAt = -10;
    double vanishAt = -10;
    double scale = 1.0;
    double wiggle = 0.0;
    double creepLift = 0.0;
    bool facingRight = true;
    bool active = false;
};

struct KoiFish {
    double x = 0, y = 0, heading = 0, speed = 28, turnTarget = 0, tailPhase = 0, dartTimer = 0, size = 1.0;
    int colorKind = 0; // 0=Kohaku, 1=Yamabuki gold, 2=Showa calico
};

struct PondRipple {
    double x = 0, y = 0, bornAt = -10, maxR = 26.0;
    bool splash = false;
};

struct KoiPond {
    bool active = false;
    QPointF pos{};
    double rx = 86.0, ry = 46.0, bornAt = -10, lastVisitorAt = -10, fadeOutAt = -10, scale = 1.0;
    double lastPointerRippleAt = -10;
    std::array<KoiFish, 3> fish{};
    std::array<PondRipple, 8> ripples{};
    int nextRipple = 0;
    /** @brief Spawn the koi pond and initialize 3 gentle swimming koi fish. */
    void spawn(QPointF center, double now, double s);
    /** @brief Spawn a concentric ripple (and startle nearby koi when splash is true). */
    void addRipple(double lx, double ly, double now, double maxR, bool splash);
    /** @brief Advance koi swimming, ripples, pointer splashes, and idle fade-out. */
    void step(double now, double dt, QPointF pointerPos, double pointerSpd);
};

struct ToyBall {
    QPointF pos, speed;
    double z = 0, vz = 0, rollX = 0, rollY = 0, thrownAt = -10;
    bool grabbed = false;
    int style = 0; // 0 = pink yarn ball, 1 = green tennis ball
    /** @brief Keep this ball inside the output with 3D gravity and damped bounces. */
    void bounce(QPointF limit, double dt);
};

struct Motion {
    QPointF pos, velocity, ball, speed;
    double ballZ = 0, ballVz = 0, ballRollX = 0, ballRollY = 0, ballThrownAt = -10;
    ToyBall ball2{{}, {}, 0, 0, 0, 0, -10, false, 1};
    bool ball2Ready = false;
    StalkProp stalkProp[2];
    KoiPond pond;
    double modeBannerAt = -10;
    bool modeBannerFree = false;
    QPointF catPos, catVel;
    QPointF buddyPos, buddyVel, buddyDesk;
    double buddyHeading = -2.35, buddyBannerAt = -10;
    bool playingYarn = false;
    bool buddyReady = false, buddyAtDesk = false, buddyBannerPlay = false;
    bool draggingDesk = false;
    double buddyResizeAt = -10;
    int buddySizePx = 56;
    double last = 0, shake = 0, dizzy = -2, tap = -2, roll = -2, voice = -2, happy = -2, sit = -2;
    double typedAt = -10, typeStartAt = -10, questionAt = -10, exclaimAt = -10;
    double biteAt = -10;
    double catHeading = -2.35;
    double handSpeed = 0;
    QPointF handDelta{};
    bool hasHandSpeed = false, pettingHead = false, bellyPlaying = false;
    int typeKey = 0;
    bool typeBeat = false, questionSide = false;
    double runX = 0, runStart = 0, dirX = 0, shakeCooldown = 0;
    struct Reversal {
        double at = 0, speed = 0;
    };
    std::vector<Reversal> reversals;
    unsigned int clickSeq = 0;
    int clickButton = 0; // 0 = left, 1 = right, 2 = middle
    bool leftDown = false, rightDown = false, middleDown = false;
    bool held = false, right = false, grabbed = false, ready = false, catReady = false;
    int activeBalls() const { return ball2Ready ? 2 : 1; }
    QPointF ballPos(int i) const { return i == 1 ? ball2.pos : ball; }
    QPointF &ballPosRef(int i) { return i == 1 ? ball2.pos : ball; }
    QPointF ballVel(int i) const { return i == 1 ? ball2.speed : speed; }
    QPointF &ballVelRef(int i) { return i == 1 ? ball2.speed : speed; }
    double ballHeight(int i) const { return i == 1 ? ball2.z : ballZ; }
    double &ballHeightRef(int i) { return i == 1 ? ball2.z : ballZ; }
    double ballVertVel(int i) const { return i == 1 ? ball2.vz : ballVz; }
    double &ballVertVelRef(int i) { return i == 1 ? ball2.vz : ballVz; }
    double ballThrownTime(int i) const { return i == 1 ? ball2.thrownAt : ballThrownAt; }
    double &ballThrownTimeRef(int i) { return i == 1 ? ball2.thrownAt : ballThrownAt; }
    bool ballGrabbed(int i) const { return i == 1 ? ball2.grabbed : grabbed; }
    bool &ballGrabbedRef(int i) { return i == 1 ? ball2.grabbed : grabbed; }
    /** @brief Integrate pointer travel and accumulate quick reversals. */
    void move(QPointF next, double now);
    /** @brief Keep the yarn inside the output with damped bounces. */
    void bounce(QPointF limit, double dt);
    /** @brief Advance all ungrabbed balls and resolve 3D ball-to-ball collisions. */
    void bounceBalls(QPointF limit, double dt);
};

class Backend : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "local.CatCursor")
    Q_PROPERTY(QVariantMap data READ data NOTIFY changed)
    Q_PROPERTY(QStringList names READ names NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
  public:
    /** @brief Load presets, optionally restoring the user's preferences. */
    explicit Backend(bool persist = false);
    /** @brief Current merged character and cursor preferences. */
    QVariantMap data() const { return options; }
    /** @brief Available presets including user designs. */
    QStringList names() const;
    /** @brief Whether the cursor is enabled. */
    bool active() const { return enabled; }
    /** @brief Change a single preference. */
    Q_INVOKABLE void set(const QString &key, QVariant value);
    /** @brief Switch design while preserving cursor controls. */
    Q_INVOKABLE void choose(int index);
    /** @brief Generate a new palette. */
    Q_INVOKABLE void surprise();
    /** @brief Keep a copy of the current design. */
    Q_INVOKABLE void saveStyle(QString name);
    /** @brief Request a voice reaction. */
    Q_INVOKABLE void speak();
    /** @brief Exit even when window close is configured to hide the editor. */
    Q_INVOKABLE void quitApp();
  public slots:
    /** @brief Toggle the overlay for this session. */
    void toggle();
    /** @brief Bring the existing settings window forward. */
    void raiseStudio() { emit showRequested(); }
  signals:
    void showRequested();
    void changed();
    void meow();

  private:
    QVariantList styles;
    QVariantMap options;
    bool enabled = true, saving = false;
    void publish();
};
