#pragma once
#include <QObject>
#include <QPointF>
#include <QSize>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <vector>

struct StalkProp {
    int kind = 0; // 0=none, 4=cardboard, 5=aimDot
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
    int colorKind = 0; // 0=Kohaku, 1=Yamabuki gold, 2=Showa calico, 3=Asagi sky-blue
};

struct PondRipple {
    double x = 0, y = 0, bornAt = -10, maxR = 26.0;
    bool splash = false;
};

struct KoiPond {
    bool active = false;
    bool persistent = false;
    QPointF pos{};
    double rx = 92.0, ry = 50.0, bornAt = -10, lastVisitorAt = -10, fadeOutAt = -10, scale = 1.0;
    double lastPointerRippleAt = -10;
    double nextSpoutRippleAt = -10;
    double nextWakeRippleAt = -10;
    std::array<KoiFish, 4> fish{};
    std::array<PondRipple, 14> ripples{};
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

struct ShelfProp {
    bool active = false;
    int kind = 0; // 0=coffeeMug, 1=succulent, 2=cactusPot, 3=popcorn, 4=jingleBall, 5=bushMini
    enum class State { resting, wobbling, falling, landed, poofing } state = State::resting;
    QPointF pos{};
    QPointF vel{};
    double angle = 0;
    double angVel = 0;
    double wobblePhase = 0;
    double wobbleAmp = 0;
    double bornAt = -10;
    double stateAt = -10;
    double pushDir = 1.0;
    int bounces = 0;
    double scale = 1.0;
    int targetCatIdx = -1;
};

struct ShelfCat {
    bool active = false;
    QPointF pos{};
    QPointF vel{};
    double heading = 0.0;
    int coatKind = 0;   // 0=Siamese, 1=Silver Tabby, 2=Peachy Cream
    int presetIdx = -1; // >=0 for manually added window-edge cats
    int extraIdx = -1;  // index in Backend extraCats list (-1 for built-in 0..2)
    double sizePx = 42.0;
    double resizeAt = -10;
    int state = 0;      // 0=patrol, 1=perch, 2=approachProp, 3=inspectProp, 4=nudgeProp, 5=shoveProp, 6=watchFall
    int targetProp = -1;
    double stateT = 0;
    double watchX = 0;
    double watchY = 0;
};

struct ExtraFloorCat {
    bool active = false;
    int id = -1;
    int extraIdx = -1;
    int presetIdx = 0;
    bool freeRoam = true;
    double sizePx = 56.0;
    QPointF pos{};
    QPointF vel{};
    double heading = -2.35;
    double bannerAt = -10;
    bool bannerFree = true;
    double resizeAt = -10;
};

struct PlayFight {
    enum class Phase { none, lockOn, crabHop, boxSwat, tumble, pause, chaseRev };
    bool active = false;
    Phase phase = Phase::none;
    int catA = -1; // 0=Main, 1=Buddy, 2=Companion, 10..15=ExtraFloorCat[0..5]
    int catB = -1;
    int topCat = 0; // which participant (catA or catB) is currently on top / stalking
    double phaseT = 0.0;
    double phaseDur = 1.0;
    double cooldownUntil = 8.0;
    QPointF arenaCenter{};
    double arenaAngle = 0.0;
    int swatBeat = 0;
    double lastSwatAt = -10.0;
    QPointF swatPopPos{};
    bool demoForceTrigger = false;
};

struct Motion {
    static constexpr int kMaxShelfCats = 9; // 0..2 built-in + up to 6 extra window-edge cats
    static constexpr int kMaxShelfProps = 4;
    static constexpr int kMaxExtraCats = 6;
    PlayFight playFight{};
    std::array<ShelfCat, kMaxShelfCats> shelfCats{};
    std::array<ShelfProp, kMaxShelfProps> shelfProps{};
    std::array<ExtraFloorCat, kMaxExtraCats> extraFloorCats{};
    double catResizeAt = -10;
    int catResizePx = 64;
    double cat2ResizeAt = -10;
    int cat2ResizePx = 64;
    double shelfPropResizeAt = -10;
    int shelfPropResizePct = 100;
    QPointF shelfPropResizePos{};
    QPointF lastFallPos{};
    double lastFallAt = -10;
    bool lastFallLanded = false;
    QPointF pos, velocity, ball, speed;
    double ballZ = 0, ballVz = 0, ballRollX = 0, ballRollY = 0, ballThrownAt = -10;
    ToyBall ball2{{}, {}, 0, 0, 0, 0, -10, false, 1};
    bool ball2Ready = false;
    static constexpr int kMaxPonds = 4;
    StalkProp stalkProp[3];
    KoiPond pond;
    std::array<KoiPond, 3> extraPonds{};
    int draggingPondIdx = -1;
    int pondCatPond[3] = {-1, -1, -1}; // 0=Player, 1=Buddy, 2=Companion -> pond index or -1
    int pondCatSlot[3] = {-1, -1, -1}; // claimed rim slot 0..4 or -1
    double pondResizeAt = -10;
    int pondResizeIdx = -1;
    int pondResizePct = 100;
    KoiPond &pondAt(int i) { return i == 0 ? pond : extraPonds[std::clamp(i - 1, 0, 2)]; }
    const KoiPond &pondAt(int i) const { return i == 0 ? pond : extraPonds[std::clamp(i - 1, 0, 2)]; }
    int activePondCount() const {
        int n = 0;
        for (int i = 0; i < kMaxPonds; ++i)
            if (pondAt(i).active)
                ++n;
        return n;
    }
    double modeBannerAt = -10;
    bool modeBannerFree = false;
    QPointF catPos, catVel;
    QPointF cat2Pos, cat2Vel;
    double cat2Heading = -2.35, cat2BannerAt = -10;
    bool cat2Ready = false, cat2BannerFree = false;
    QPointF buddyPos, buddyVel, buddyDesk;
    double buddyHeading = -2.35, buddyBannerAt = -10;
    int buddyBannerMode = 0;
    bool playingYarn = false;
    bool buddyReady = false, buddyAtDesk = false, buddyBannerPlay = false;
    bool draggingDesk = false;
    bool draggingPond = false;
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
    bool fullscreenActive = false, movieActive = false;
    // Optional demo choreography hooks (inactive by default in live app).
    int demoForceStalkKind[3] = {0, 0, 0};         // 0=normal, 4=cardboard box, 5=laser reticle (0=main,1=buddy,2=comp)
    double demoStalkDur = 0.0;                     // >0 overrides ball stalk duration (seconds)
    bool demoForcePond[3] = {false, false, false}; // true forces immediate pond climb when in free-roam
    int demoTargetBall[3] = {-1, -1, -1};          // >=0 pins targetBallIdx in free-roam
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
    /** @brief Add a manually controlled extra cat ("follow", "roam", or "shelf"). */
    Q_INVOKABLE void addExtraCat(const QString &role = QStringLiteral("roam"));
    /** @brief Remove a manually added extra cat by list index. */
    Q_INVOKABLE void removeExtraCat(int index);
    /** @brief Update size, preset, or role for a manually added extra cat. */
    Q_INVOKABLE void updateExtraCat(int index, const QString &field, QVariant value);
    /** @brief Return a renderable style map for a preset index with global whiteOutline applied. */
    QVariantMap styleForPreset(int index) const;
    /** @brief Request a voice reaction. */
    Q_INVOKABLE void speak();
    /** @brief Launch the interactive HD demo visualizer window. */
    Q_INVOKABLE void launchDemo();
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
