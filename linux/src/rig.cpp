#include "rig.h"
#include <QRandomGenerator>
#include <array>
#include <bit>
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <glm/glm.hpp>
#include <numbers>

namespace cat {
using V2 = glm::vec2;
using V3 = glm::vec3;
using V4 = glm::vec4;
using std::abs;
using std::cos;
using std::sin;
constexpr float PI = std::numbers::pi_v<float>;
/** @brief Match upstream single-precision arithmetic. */
float min(float x, float y) { return std::min(x, y); }
/** @brief Match upstream single-precision arithmetic. */
float max(float x, float y) { return std::max(x, y); }
/** @brief Bound joint movement. */
float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
/** @brief Clamp a normalized parameter. */
float clamp01(float x) { return clamp(x, 0, 1); }
/** @brief Ease into and out of a transition. */
float smooth(float x) {
    float t = clamp01(x);
    return t * t * (3 - 2 * t);
}
/** @brief Return the periodic walking phase. */
float frac(float x) { return x - std::floor(x); }
/** @brief Take the short turn through a heading discontinuity. */
float wrapAngle(float x) { return std::remainder(x, 2 * PI); }
/** @brief Vary intervals between blinks and ear twitches. */
float randomRange(double a, double b) { return a + (b - a) * QRandomGenerator::global()->generateDouble(); }
/** @brief Convert an upstream RGB string into shader components. */
V4 vec(QString hex) {
    QColor c("#" + hex);
    return {c.redF(), c.greenF(), c.blueF(), 1};
}
enum class Act {
    idle,
    walk,
    run,
    sit,
    loading,
    sleep,
    wake,
    leftPaw,
    rightPaw,
    bothPaws,
    drag,
    fall,
    purr,
    stretch,
    meow,
    roll
};
enum class EyeMode { open, happy, closed, dizzy };
enum class Animal { cat, fox, bunny, bear, dog };
enum class Accessory { none, collar, bow, santa, cape };
enum class Part { body, neck, head, foreleg, forelow, hindleg, hindlow, paw, ear, tail, acc, white, muzzle };
struct Prim {
    V4 a, b, sh, up, info;
};
struct Uniforms {
    V4 view, headC, headF, headL, headU, fur, fur2, eye, pupil, outline, line, inner, acc, p1, p2, p3;
};
static_assert(sizeof(Prim) == 80 && sizeof(Uniforms) == 256);
struct RigFrame {
    std::vector<Prim> prims;
    Uniforms u;
    V2 head, earTop, paw;
};
struct Style {
    Animal animal;
    Accessory accessory;
    int pattern;
    QString fur, fur2, eye, pupil, outline, inner, accessoryColor;
    float chub, head, ears, tail, fluff, eyeSize, pupilSize, outlineWidth = 1;
    bool nose;
    /** @brief Translate the editor's named fields into the shader's stable indices. */
    explicit Style(const QVariantMap &s) {
        auto name = [&](const char *key) { return s.value(key).toString(); };
        animal = Animal(QStringList{"cat", "fox", "bunny", "bear", "dog"}.indexOf(name("animal")));
        accessory =
            Accessory(QStringList{"none", "collar", "bow", "santa", "cape"}.indexOf(name("accessory")));
        pattern =
            QStringList{"solid", "tabby", "tuxedo", "patches", "points", "spots", "suit", "hood"}.indexOf(
                name("pattern"));
        fur = name("fur");
        fur2 = name("fur2");
        eye = name("eye");
        pupil = name("pupil");
        outline = name("outline");
        inner = name("inner");
        accessoryColor = name("accessoryColor");
        chub = s.value("chub").toFloat();
        head = s.value("head").toFloat();
        ears = s.value("ears").toFloat();
        tail = s.value("tail").toFloat();
        fluff = s.value("fluff").toFloat();
        eyeSize = s.value("eyeSize").toFloat();
        pupilSize = s.value("pupilSize").toFloat();
        outlineWidth = s.value("whiteOutline", false).toBool() ? 1.0f : 0.0f;
        nose = s.value("nose").toBool();
    }
};
#include "rig.inc"
constexpr const char *fragment =
#include "shader.inc"
    ;
/** @brief Keep the offscreen shader separate from Qt Quick's graphics context. */
struct Scope {
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext context = eglGetCurrentContext();
    EGLSurface draw = eglGetCurrentSurface(EGL_DRAW), read = eglGetCurrentSurface(EGL_READ);
    EGLenum api = eglQueryAPI();
    EGLDisplay active;
    /** @brief Bind desktop OpenGL only while rendering a frame. */
    explicit Scope(EGLDisplay d) : active(d) { eglBindAPI(EGL_OPENGL_API); }
    /** @brief Give the render thread its previous context back. */
    ~Scope() {
        eglMakeCurrent(active, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglBindAPI(api);
        if (context)
            eglMakeCurrent(display, draw, read, context);
    }
};
class Renderer {
    EGLDisplay display = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
    EGLContext context{};
    GLuint program{}, buffers[2]{}, target{}, texture{}, vao{};
    /** @brief Fail clearly if the GPU cannot compile the translated shader. */
    void attach(GLenum kind, const char *source) {
        GLuint shader = glCreateShader(kind);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char msg[2048]{};
            glGetShaderInfoLog(shader, sizeof(msg), nullptr, msg);
            qFatal("event=shader_failed reason=%s", msg);
        }
        glAttachShader(program, shader);
        glDeleteShader(shader);
    }
    /** @brief Make the offscreen context current. */
    void bind() {
        if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
            qFatal("event=egl_bind_failed code=%x", eglGetError());
    }

  public:
    /** @brief Compile once per rendering thread. Only the small cat texture is read back. */
    Renderer() {
        if (!eglInitialize(display, nullptr, nullptr))
            qFatal("event=egl_init_failed");
        Scope scope(display);
        const EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE};
        context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
        if (!context)
            qFatal("event=egl_context_failed code=%x", eglGetError());
        bind();
        program = glCreateProgram();
        attach(GL_VERTEX_SHADER, R"(#version 430 core
void main() { vec2 xy=vec2(gl_VertexID & 2,(gl_VertexID<<1)&2); gl_Position=vec4(xy*2.-1.,0.,1.); })");
        attach(GL_FRAGMENT_SHADER, fragment);
        glLinkProgram(program);
        GLint ok;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
            qFatal("event=shader_link_failed");
        glUseProgram(program);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(2, buffers);
        for (int i = 0; i < 2; ++i) {
            glBindBufferBase(GL_UNIFORM_BUFFER, i, buffers[i]);
            glBufferData(GL_UNIFORM_BUFFER, i ? 100 * sizeof(Prim) : sizeof(Uniforms), nullptr,
                         GL_STREAM_DRAW);
        }
        glGenFramebuffers(1, &target);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 960, 880);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            qFatal("event=framebuffer_incomplete");
        qInfo("event=rig_ready gpu=%s", glGetString(GL_RENDERER));
    }
    /** @brief Destroy the unshared context and all graphics resources it owns. */
    ~Renderer() { eglDestroyContext(display, context); }
    /** @brief Read rows in shader order, which already has its origin at the top. */
    QImage render(RigFrame &frame, float scale) {
        Scope scope(display);
        bind();
        int w = std::ceil(240 * scale), h = std::ceil(220 * scale);
        frame.u.view.x = scale;
        frame.u.view.y = h;
        glBindBuffer(GL_UNIFORM_BUFFER, buffers[0]);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(Uniforms), &frame.u);
        glBindBuffer(GL_UNIFORM_BUFFER, buffers[1]);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, frame.prims.size() * sizeof(Prim), frame.prims.data());
        glViewport(0, 0, w, h);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
        if (auto error = glGetError())
            qFatal("event=render_failed code=%x", error);
        return image;
    }
};

/** @brief Autonomous cat brain ported from upstream Follower.cs with spring pursuit & idle life. */
struct Player {
    enum class Hunt { none, stalk, pounce };
    Animator a{};
    double previous = -1;
    double lastDizzy = -2, lastHappy = -2, lastVoice = -2, lastRoll = -2;
    double nextStretch = 12, nextWander = 8, wanderUntil = -1, batCooldown = 0;
    double smoothSpeed = 0;
    Hunt hunt = Hunt::none;
    double huntT = 0, stalkDuration = .56, huntCooldown = 0, lastDist = 0, cursorSpeed = 0;
    float stalkWeight = 0, pounceWeight = 0;
    float typeWeight = 0, typePulse = 0;
    enum class BellyPhase { grapple, kickBurst, pause, bite };
    enum class BallAct { roam, chase, wrestle, pond };
    float headPetWeight = 0, bellyWeight = 0, ballWrestleWeight = 0;
    double headPetHold = 0, bellyCharge = 0, bellyT = 0, bellyCooldown = 0;
    double nextBite = 1.4, biteAt = -10, purrSoundCooldown = 0;
    BellyPhase bellyPhase = BellyPhase::grapple;
    BallAct ballAct = BallAct::chase;
    double ballActT = 0, ballActDur = 0;
    int ballBatsInRow = 0;
    int targetBallIdx = 0;
    int chaseBurstLimit = 2;
    int lastPropKind = 0;
    double chaseTimer = 0, rushTimer = 0, pondDabCooldown = 0;
    double seenThrowAt[2] = {-10, -10};
    bool isBallStalk = false, fromRush = false;
    float stalkStepPhase = 0, stalkCreepEnv = 0;
    QPointF roamTarget{}, pondPerch{};
    float ballWrestleSide = 1.0f;
    QPointF ballWrestleCatPos{};

    static void beginStalkProp(StalkProp &sp, int &lastKind, QPointF catPos, QPointF ballPos, double scale,
                               double t, double viewW, double viewH) {
        int kind = 1 + int(randomRange(0, 6)) % 6;
        if (kind == lastKind)
            kind = 1 + (kind % 6);
        lastKind = kind;
        double dx = ballPos.x() - catPos.x();
        double dy = ballPos.y() - catPos.y();
        double d = std::max(1.0, std::hypot(dx, dy));
        double ux = dx / d;
        double uy = dy / d;
        sp.kind = kind;
        sp.bornAt = t;
        sp.vanishAt = -10;
        sp.scale = scale;
        sp.wiggle = 0;
        sp.creepLift = 0;
        sp.facingRight = ux >= 0;
        sp.active = true;
        if (kind == 4) {
            sp.pos = catPos + QPointF(0, 6.0 * scale);
        } else if (kind == 5) {
            sp.pos = ballPos;
            sp.aimFrom = catPos + QPointF(ux * 14.0 * scale, -18.0 * scale);
            sp.aimTo = ballPos;
        } else {
            double px = std::clamp(catPos.x() + ux * 20.0 * scale, 60.0 * scale, viewW - 60.0 * scale);
            double py = std::clamp(catPos.y() + std::max(9.0 * scale, uy * 14.0 * scale + 11.0 * scale),
                                   72.0 * scale, viewH - 36.0 * scale);
            sp.pos = QPointF(px, py);
        }
    }
    static void dismissStalkProp(StalkProp &sp, double t) {
        if (sp.active && sp.vanishAt < 0)
            sp.vanishAt = t;
    }
    static void tickStalkProp(StalkProp &sp, double t) {
        if (sp.active && sp.vanishAt >= 0 && t - sp.vanishAt >= .28) {
            sp.active = false;
            sp.kind = 0;
            sp.vanishAt = -10;
        }
    }
    static QPointF pickPondCenter(QPointF buddyDesk, double viewW, double viewH) {
        double minX = std::min(viewW * .5, 140.0);
        double maxX = std::max(minX, viewW - 140.0);
        double minY = std::min(viewH * .5, 130.0);
        double maxY = std::max(minY, viewH - 110.0);
        QPointF best(viewW * .5, viewH * .55);
        double bestScore = -1.0;
        for (int i = 0; i < 6; ++i) {
            QPointF cand(randomRange(minX, maxX), randomRange(minY, maxY));
            double dDesk = std::hypot(cand.x() - buddyDesk.x(), cand.y() - buddyDesk.y());
            double score = dDesk >= 240.0 ? (240.0 + randomRange(0, 80.0)) : dDesk;
            if (score > bestScore) {
                bestScore = score;
                best = cand;
            }
        }
        return best;
    }
    static QPointF pickPondPerch(const KoiPond &pond, bool isBuddy, double scale) {
        double ang = isBuddy ? randomRange(-.55, .45) : randomRange(2.7, 3.65);
        return pond.pos + QPointF(std::cos(ang) * (pond.rx * pond.scale + 18.0 * scale),
                                  std::sin(ang) * (pond.ry * pond.scale + 8.0 * scale));
    }
    double phaseT = 0, phaseDur = .42;
    float kickEnv = 0, kickPhase = 0, pauseLook = 0, biteChomp = 0;
    bool nextPauseToBite = true;
    float petLocalLeft = 0, petLocalY = 0;
    float bellySide = 1.0f;
    QPointF grabAnchor{}, bellyTargetCatPos{}, hugOffset{}, escapePull{}, lastCursorForPet{};
    bool headPetting = false, bellyPlaying = false;
    double nowT = 0, typedAt = -10, questionAt = -10, exclaimAt = -10;
    bool questionSide = false, typeBeat = false;
    QPointF lastMousePos{};

    static QPointF rigPointToScreen(V3 q, const Pose &pose, float heading, QPointF catPos, double k) {
        constexpr float pivot = 23.0f;
        q.z -= pivot;
        if (abs(pose.rollX) > .01f || abs(pose.rollY) > .01f) {
            float cx = cos(pose.rollX), sx = sin(pose.rollX);
            float cy = cos(pose.rollY), sy = sin(pose.rollY);
            V3 a(q.x * cy + q.z * sy, q.y, -q.x * sy + q.z * cy);
            q = V3(a.x, a.y * cx - a.z * sx, a.y * sx + a.z * cx);
        }
        q.z += pivot;
        q.x *= 1.0f - pose.squash * .5f;
        q.y *= 1.0f - pose.squash * .5f;
        q.z = q.z * (1.0f + pose.squash) + pose.lift;
        float ch = cos(heading), sh = sin(heading);
        float wx = q.x * ch - q.y * sh;
        float wy = q.x * sh + q.y * ch;
        return QPointF(catPos.x() + wx * .64 * k,
                       catPos.y() - (wy * .42f + q.z * .9075f) * .64 * k);
    }

    static Pose makeBellyPose(const Pose &base, float side, float bt, float kickAmt, float kickPhaseVal,
                              float chomp, float pauseCock) {
        float hug = sin(kickPhaseVal * .5f) * 1.4f * kickAmt + chomp * 1.6f;
        float k1 = sin(kickPhaseVal) * kickAmt;
        float k2 = sin(kickPhaseVal + PI * .88f) * kickAmt;
        Pose bp = base;
        bp.rollX = side * PI * .44f + sin(bt * 3.5f) * .035f * (.3f + .7f * kickAmt);
        bp.rollY = 0.0f;
        bp.lift = 0.0f;
        bp.squash = 0.0f;
        // Arched side-lying spine
        bp.hip = V3(-16.0f, 0.0f, 29.0f);
        bp.chest = V3(11.0f, 0.0f, 30.0f);
        bp.hipR = 16.5f;
        bp.chestR = 14.5f;
        // Head upright & focused on the cursor; cocks during pauses, gentle bite-and-hold during bites
        bp.head = V3(25.0f - chomp * 2.4f, side * (1.0f + chomp * 1.4f),
                     29.0f - chomp * 3.5f + abs(pauseCock) * 2.0f);
        bp.headYaw = side * (.50f + chomp * .16f - pauseCock * .15f);
        bp.headPitch = -.42f - chomp * .16f + abs(pauseCock) * .12f;
        bp.headRoll = -side * (.95f - chomp * .06f) + pauseCock * .35f;
        bp.earBack = clamp(.10f + kickAmt * .35f + chomp * .28f - abs(pauseCock) * .06f, 0.0f, .85f);
        bp.eyeOpen = 1.0f;
        bp.mouth = max(bp.mouth, chomp * .68f);
        // Front paws wrapping snugly around the hug pocket (symmetric for side = +-1)
        V3 frontTop(9.5f + hug, side * 4.5f, 4.5f);
        V3 frontLow(12.0f - hug * .4f, -side * 4.8f, 7.5f);
        bp.fl = side > 0 ? frontTop : frontLow;
        bp.fr = side > 0 ? frontLow : frontTop;
        // Hind paws coiled still when kickAmt == 0, rapid asymmetrical piston kicks when kickAmt > 0
        V3 hindTop(-6.0f + k1 * 10.5f, side * 4.5f, 6.5f + max(0.0f, k1) * 3.5f);
        V3 hindLow(-7.5f + k2 * 9.5f, -side * 5.0f, 8.5f + max(0.0f, k2) * 3.0f);
        bp.hl = side > 0 ? hindTop : hindLow;
        bp.hr = side > 0 ? hindLow : hindTop;
        // Tail trailing gently behind rump with subtle tip twitch
        bp.tailBase = V3(-11.0f, 0.0f, -2.0f);
        bp.tailUp = -.15f;
        bp.tailCurl = .08f;
        bp.tailSide = side * .35f + sin(bt * 4.5f) * (.25f + .30f * kickAmt);
        bp.tailWave = .14f + .10f * kickAmt;
        return bp;
    }

    float chompAt(double at) const {
        double bdt = at - biteAt;
        if (biteAt < 0 || bdt < 0 || bdt >= .40)
            return 0.0f;
        return abs(sin(float(bdt) * 24.0f)) * (1.0f - float(bdt / .40));
    }
    bool hasMousePos = false;
    unsigned int seenClick = 0;
    QPointF downAt{}, wanderTarget{};
    float wanted = -2.35f;
    bool dragging = false, hasWander = false, chasing = false, pawRight = false;

    static Pose mixPose(const Pose &from, const Pose &to, float w) {
        using Values = std::array<float, 42>;
        auto x = std::bit_cast<Values>(from);
        auto y = std::bit_cast<Values>(to);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] += (y[i] - x[i]) * w;
        return std::bit_cast<Pose>(x);
    }

    static bool hasDuration(Act act) {
        switch (act) {
        case Act::leftPaw:
        case Act::rightPaw:
        case Act::bothPaws:
        case Act::fall:
        case Act::purr:
        case Act::stretch:
        case Act::wake:
        case Act::meow:
            return true;
        default:
            return false;
        }
    }

    static bool isFinished(const Animator &anim) {
        switch (anim.act) {
        case Act::leftPaw:
        case Act::rightPaw:
            return anim.t >= .42f;
        case Act::bothPaws:
            return anim.t >= .5f;
        case Act::fall:
            return anim.t >= 2.6f;
        case Act::purr:
            return anim.t >= 2.0f;
        case Act::stretch:
            return anim.t >= 1.3f;
        case Act::wake:
            return anim.t >= .9f;
        case Act::meow:
            return anim.t >= 1.1f;
        default:
            return false;
        }
    }

    CatStep step(Motion &m, const QVariantMap &s, double t, QSize viewport) {
        CatStep out;
        if (!m.ready)
            return out;
        double dt = previous < 0 ? 1.0 / 60.0 : clamp(t - previous, .001, .05);
        previous = t;

        double k = std::max(.3, s.value("size").toDouble() / 64.0);
        double pawReach = 33.0 * .64 * k;
        double extra = s.value("distance").toDouble();
        double gap = pawReach + extra;
        double idleSetting = std::max(2.0, s.value("idle").toDouble());
        bool yarnOn = s.value("yarn").toBool();
        bool freeRoam = s.value("freeRoam").toBool();
        bool buddyOn = s.value("buddy", true).toBool();

        double viewW = std::max(200.0, double(viewport.width()));
        double viewH = std::max(200.0, double(viewport.height()));
        double marginX = 46 * k;
        double marginTop = 64 * k;
        double marginBottom = 30 * k;
        auto clampSpot = [&](QPointF q) {
            return QPointF(std::clamp(q.x(), marginX, viewW - marginX),
                           std::clamp(q.y(), marginTop, viewH - marginBottom));
        };

        if (!m.catReady) {
            // Spawn slightly beside the pointer so the cat trots over to greet it on launch.
            m.catPos = clampSpot(m.pos + QPointF(gap + 42, 22));
            m.catVel = {};
            m.catReady = true;
            wanted = -2.35f;
            a.heading = -2.35f;
            a.seek(t);
            nextStretch = 11 + randomRange(0, 5);
            nextWander = 7 + randomRange(0, 4);
            lastMousePos = m.pos;
            hasMousePos = true;
            lastDist = std::hypot(m.pos.x() - m.catPos.x(), m.pos.y() - m.catPos.y());
            cursorSpeed = 0;
        }

        double rawJump = hasMousePos ? std::hypot(m.pos.x() - lastMousePos.x(), m.pos.y() - lastMousePos.y())
                                     : 0.0;
        double instCursorSpd = rawJump / dt;
        cursorSpeed += (instCursorSpd - cursorSpeed) * (1 - std::exp(-18.0 * dt));
        if (instCursorSpd > cursorSpeed)
            cursorSpeed = instCursorSpd;
        lastMousePos = m.pos;
        hasMousePos = true;

        double idleTime = std::max(0.0, t - std::max({m.last, m.tap, m.roll, m.voice}));
        if (idleTime < .1) {
            hasWander = false;
            wanderUntil = -1;
            nextWander = 7 + randomRange(0, 4);
        }

        // Handle clicks, drag start, and one-shot reactions.
        bool clickedLeft = false, clickedRight = false, clickedBoth = false;
        if (m.clickSeq != seenClick) {
            seenClick = m.clickSeq;
            if (!freeRoam) {
                if (m.clickButton == 0) {
                    clickedLeft = true;
                    downAt = m.pos;
                } else if (m.clickButton == 1) {
                    clickedRight = true;
                } else {
                    clickedBoth = true;
                }
                hasWander = false;
                wanderUntil = -1;
            }
        }
        if (freeRoam || !m.leftDown) {
            dragging = false;
        } else if (std::hypot(m.pos.x() - downAt.x(), m.pos.y() - downAt.y()) > 6) {
            dragging = true;
        }

        bool newDizzy = m.dizzy > lastDizzy && m.dizzy >= 0;
        bool newHappy = m.happy > lastHappy && m.happy >= 0;
        bool newVoice = m.voice > lastVoice && m.voice >= 0;
        bool newRoll = m.roll > lastRoll && m.roll >= 0;
        if (newDizzy)
            lastDizzy = m.dizzy;
        if (newHappy)
            lastHappy = m.happy;
        if (newVoice)
            lastVoice = m.voice;
        if (newRoll)
            lastRoll = m.roll;

        // Decide what the cat is trying to reach: 3D toy balls, free-roam/idle wander spot, or pointer.
        int nBalls = m.activeBalls();
        targetBallIdx = std::clamp(targetBallIdx, 0, nBalls - 1);
        double maxBallSpd = 0;
        bool anyBallThrownRecent = false;
        for (int i = 0; i < nBalls; ++i) {
            QPointF bv = m.ballVel(i);
            maxBallSpd = std::max(maxBallSpd, std::hypot(bv.x(), bv.y()));
            double ta = m.ballThrownTime(i);
            if (ta >= 0 && t - ta < 5.0)
                anyBallThrownRecent = true;
        }
        bool playingYarn = yarnOn && !headPetting && !bellyPlaying &&
                           a.act != Act::fall && a.act != Act::purr && a.act != Act::roll &&
                           (freeRoam || (!m.held && !dragging &&
                                         (idleTime > 2.2 || (anyBallThrownRecent && t - m.last > .35))));
        double sleepAfter = yarnOn ? std::max(idleSetting, 45.0) : idleSetting;
        if (!freeRoam && idleTime > sleepAfter)
            playingYarn = false;
        m.playingYarn = playingYarn;
        if (!playingYarn && ballAct != BallAct::chase) {
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
        }
        auto pickRoamTarget = [&]() {
            QPointF best = clampSpot(QPointF(randomRange(marginX + 50, viewW - marginX - 50),
                                             randomRange(marginTop + 40, viewH - marginBottom - 40)));
            double bestScore = -1.0;
            for (int kTry = 0; kTry < 6; ++kTry) {
                QPointF cand = clampSpot(QPointF(randomRange(marginX + 50, viewW - marginX - 50),
                                                 randomRange(marginTop + 40, viewH - marginBottom - 40)));
                double minDist = 1e9;
                for (int i = 0; i < nBalls; ++i) {
                    QPointF bp = m.ballPos(i);
                    minDist = std::min(minDist, std::hypot(cand.x() - bp.x(), cand.y() - bp.y()));
                }
                double score = minDist >= 380.0 ? (380.0 + randomRange(0, 120.0)) : minDist;
                if (score > bestScore) {
                    bestScore = score;
                    best = cand;
                }
            }
            return best;
        };
        auto pickTargetBall = [&](int preferDifferentFrom) {
            std::vector<int> farBalls, freeBalls;
            for (int i = 0; i < nBalls; ++i) {
                if (m.ballGrabbed(i))
                    continue;
                freeBalls.push_back(i);
                QPointF bp = m.ballPos(i);
                if (std::hypot(bp.x() - m.catPos.x(), bp.y() - m.catPos.y()) >= 260.0)
                    farBalls.push_back(i);
            }
            const auto &pool = !farBalls.empty() ? farBalls : (!freeBalls.empty() ? freeBalls : std::vector<int>{0});
            if (pool.size() == 1)
                return pool[0];
            if (preferDifferentFrom >= 0 && randomRange(0, 1) < .70) {
                std::vector<int> others;
                for (int idx : pool)
                    if (idx != preferDifferentFrom)
                        others.push_back(idx);
                if (!others.empty())
                    return others[int(randomRange(0, double(others.size()))) % int(others.size())];
            }
            return pool[int(randomRange(0, double(pool.size()))) % int(pool.size())];
        };
        auto enterRoam = [&](double minDur, double maxDur) {
            ballAct = BallAct::roam;
            roamTarget = pickRoamTarget();
            ballActT = 0;
            ballActDur = randomRange(minDur, maxDur);
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            dismissStalkProp(m.stalkProp[0], t);
        };
        auto enterPond = [&]() {
            if (!m.pond.active)
                m.pond.spawn(pickPondCenter(m.buddyDesk, viewW, viewH), t, std::clamp(k, .75, 1.35));
            m.pond.fadeOutAt = -10;
            m.pond.lastVisitorAt = t;
            pondPerch = clampSpot(pickPondPerch(m.pond, false, k));
            ballAct = BallAct::pond;
            ballActT = 0;
            ballActDur = randomRange(6.5, 11.0);
            pondDabCooldown = randomRange(1.0, 1.8);
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            dismissStalkProp(m.stalkProp[0], t);
        };
        tickStalkProp(m.stalkProp[0], t);
        if (!playingYarn)
            dismissStalkProp(m.stalkProp[0], t);
        bool justSawThrow = false;
        for (int i = 0; i < nBalls; ++i) {
            double ta = m.ballThrownTime(i);
            if (ta >= 0 && ta > seenThrowAt[i]) {
                seenThrowAt[i] = ta;
                if (playingYarn && t - ta < .85 && ballAct != BallAct::wrestle && !headPetting &&
                    !bellyPlaying) {
                    targetBallIdx = i;
                    ballAct = BallAct::chase;
                    ballActT = 0;
                    chaseTimer = 0;
                    ballBatsInRow = 0;
                    rushTimer = 0;
                    fromRush = false;
                    huntCooldown = std::min(huntCooldown, t);
                    justSawThrow = true;
                }
            }
        }
        bool wanderAllowed = !yarnOn && !headPetting && !bellyPlaying && !playingYarn &&
                             a.act != Act::fall && a.act != Act::purr &&
                             (freeRoam || (!m.held && idleSetting >= 12.0 && idleTime > 6.5 &&
                                           idleTime < sleepAfter - 4.0));

        QPointF curBall = m.ballPos(targetBallIdx);
        QPointF curBallVel = m.ballVel(targetBallIdx);
        double curBallZ = m.ballHeight(targetBallIdx);
        bool curBallGrabbed = m.ballGrabbed(targetBallIdx);
        double ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
        QPointF focus = m.pos;
        double targetGap = gap;
        bool directSpot = false;
        bool wantBallStalk = justSawThrow;
        if (playingYarn) {
            if (curBallGrabbed) {
                if (nBalls > 1 && !m.ballGrabbed(1 - targetBallIdx) && ballAct == BallAct::chase) {
                    targetBallIdx = 1 - targetBallIdx;
                    curBall = m.ballPos(targetBallIdx);
                    curBallVel = m.ballVel(targetBallIdx);
                    curBallZ = m.ballHeight(targetBallIdx);
                    curBallGrabbed = false;
                    ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
                } else {
                    ballAct = BallAct::chase;
                    ballActT = 0;
                    rushTimer = 0;
                    fromRush = false;
                    focus = clampSpot(curBall);
                    targetGap = std::max(gap, 110.0);
                }
            }
            if (!curBallGrabbed && ballAct == BallAct::wrestle) {
                focus = clampSpot(curBall);
                targetGap = 0;
                directSpot = true;
                ballActT += dt;
                float wp = clamp01(float(ballActT / std::max(.05, ballActDur)));
                float burst = sin(PI * wp);
                kickEnv += (burst - kickEnv) * float(1 - std::exp(-12.0 * dt));
                kickPhase += float(dt) * (15.5f + 7.5f * burst);
                pauseLook += (0.0f - pauseLook) * float(1 - std::exp(-9.0 * dt));
                biteChomp = wp > .35f && wp < .68f
                                ? smooth((wp - .35f) / .10f) * (1.0f - smooth((wp - .58f) / .10f))
                                : 0.0f;
                if (ballActT >= ballActDur) {
                    out.batYarn = true;
                    out.batBallIdx = targetBallIdx;
                    out.batStyle = 3;
                    QPointF kickDir(-ballWrestleSide, (randomRange(0, 1) - .5) * .6);
                    double kl = std::max(1e-4, std::hypot(kickDir.x(), kickDir.y()));
                    out.batDir = kickDir / kl;
                    batCooldown = .9;
                    enterRoam(4.5, 8.0);
                }
            } else if (!curBallGrabbed && ballAct == BallAct::pond) {
                if (!m.pond.active) {
                    enterRoam(4.5, 8.0);
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                } else {
                    m.pond.lastVisitorAt = t;
                    m.pond.fadeOutAt = -10;
                    focus = pondPerch;
                    targetGap = 0;
                    directSpot = true;
                    ballActT += dt;
                    if (ballActT >= ballActDur) {
                        enterRoam(4.5, 8.0);
                        focus = roamTarget;
                    }
                }
            } else if (!curBallGrabbed && ballAct == BallAct::roam) {
                focus = roamTarget;
                targetGap = 0;
                directSpot = true;
                ballActT += dt;
                if (ballActT >= ballActDur) {
                    double pondChance = m.pond.active ? .55 : .38;
                    if (freeRoam && randomRange(0, 1) < pondChance) {
                        enterPond();
                        focus = pondPerch;
                    } else {
                        int nextIdx = pickTargetBall(targetBallIdx);
                        QPointF nb = m.ballPos(nextIdx);
                        double nd = std::hypot(nb.x() - m.catPos.x(), nb.y() - m.catPos.y());
                        if (nd < 260.0 && randomRange(0, 1) < .50) {
                            enterRoam(4.0, 7.0);
                        } else {
                            targetBallIdx = nextIdx;
                            curBall = nb;
                            curBallVel = m.ballVel(targetBallIdx);
                            curBallZ = m.ballHeight(targetBallIdx);
                            curBallGrabbed = m.ballGrabbed(targetBallIdx);
                            ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
                            ballAct = BallAct::chase;
                            ballActT = 0;
                            chaseTimer = 0;
                            ballBatsInRow = 0;
                            chaseBurstLimit = randomRange(0, 1) < .55 ? 2 : 3;
                            huntCooldown = std::min(huntCooldown, t);
                            wantBallStalk = true;
                            focus = clampSpot(curBall);
                            targetGap = pawReach + 12.0;
                            directSpot = false;
                        }
                    }
                }
            } else if (!curBallGrabbed) {
                if (hunt == Hunt::none && rushTimer <= 0)
                    chaseTimer += dt;
                if (hunt == Hunt::none && rushTimer <= 0 && chaseTimer >= 6.0) {
                    enterRoam(5.0, 9.0);
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                } else {
                    focus = clampSpot(curBall);
                    targetGap = pawReach + 12.0;
                }
            }
        } else if (wanderAllowed) {
            if (freeRoam) {
                if (!hasWander || t >= wanderUntil) {
                    wanderTarget = clampSpot(QPointF(randomRange(marginX + 40, viewW - marginX - 40),
                                                     randomRange(marginTop + 40, viewH - marginBottom - 40)));
                    hasWander = true;
                    wanderUntil = t + randomRange(5.0, 10.0);
                }
            } else if (idleTime >= nextWander && (!hasWander || t >= wanderUntil)) {
                double ang = randomRange(0, 2 * PI);
                double rad = randomRange(75, 165) + extra * .4;
                wanderTarget = clampSpot(m.pos + QPointF(std::cos(ang) * rad, std::sin(ang) * rad * .7));
                hasWander = true;
                wanderUntil = t + randomRange(4.5, 7.5);
                nextWander = idleTime + randomRange(8.5, 13.0);
            }
            if (hasWander) {
                focus = wanderTarget;
                targetGap = 0;
                directSpot = true;
            }
        }

        double dx = focus.x() - m.catPos.x();
        double dy = focus.y() - m.catPos.y();
        double dist = std::hypot(dx, dy);
        double distJump = dist - lastDist;
        lastDist = dist;

        // Compute exact projected head & torso screen zones from the live pose.
        QPointF headScreen = rigPointToScreen(a.pose.head, a.pose, a.heading, m.catPos, k);
        QPointF torsoScreen = rigPointToScreen((a.pose.hip + a.pose.chest) * .5f, a.pose, a.heading, m.catPos, k);
        double headRadius = std::max(26.0, 26.0 * k);
        double torsoRadius = std::max(28.0, 28.0 * k);
        double dHead = std::hypot(m.pos.x() - headScreen.x(), m.pos.y() - headScreen.y());
        double dTorso = std::hypot(m.pos.x() - torsoScreen.x(), m.pos.y() - torsoScreen.y());
        double handSpd = m.hasHandSpeed ? m.handSpeed : cursorSpeed;
        if (m.pond.active)
            m.pond.step(t, dt, m.pos, handSpd);
        bool typingNow = !buddyOn && !freeRoam && !playingYarn && m.typedAt >= 0 && t - m.typedAt < 2.5;
        bool ballWrestling = playingYarn && ballAct == BallAct::wrestle;
        bool petBlocked = m.held || dragging || ballWrestling || clickedLeft || clickedRight || clickedBoth ||
                          newDizzy || newVoice || newRoll || typingNow || hunt != Hunt::none ||
                          a.act == Act::fall || a.act == Act::roll;

        // Directional head petting vs torso belly-trap play (grapple -> kick burst -> pause/tilt -> bite).
        if (bellyPlaying) {
            bellyT += dt;
            escapePull = escapePull * std::exp(-3.5 * dt) + m.handDelta;
            double dAnchor = std::hypot(m.pos.x() - grabAnchor.x(), m.pos.y() - grabAnchor.y());
            bool pulledAway = m.hasHandSpeed ? (std::hypot(escapePull.x(), escapePull.y()) >= 95.0)
                                             : (dAnchor > 110.0);
            bool breakFree = petBlocked || handSpd >= 750.0 || pulledAway || bellyT >= 12.0;
            if (breakFree) {
                bellyPlaying = false;
                bellyCharge = 0;
                bellyPhase = BellyPhase::grapple;
                phaseT = 0;
                kickEnv = 0;
                pauseLook = 0;
                biteChomp = 0;
                escapePull = {};
                hugOffset = {};
                bellyCooldown = t + 1.2;
                out.tugCursor = false;
            } else {
                phaseT += dt;
                float targetKick = 0.0f;
                float targetLook = 0.0f;
                switch (bellyPhase) {
                case BellyPhase::grapple:
                    biteChomp = 0.0f;
                    if (phaseT >= phaseDur) {
                        bellyPhase = BellyPhase::kickBurst;
                        phaseT = 0;
                        phaseDur = randomRange(.55, .90);
                    }
                    break;
                case BellyPhase::kickBurst: {
                    float burst = sin(PI * clamp01(float(phaseT / std::max(.05, phaseDur))));
                    targetKick = burst;
                    kickPhase += float(dt) * (14.5f + 7.5f * burst);
                    biteChomp = 0.0f;
                    if (phaseT >= phaseDur) {
                        bellyPhase = BellyPhase::pause;
                        phaseT = 0;
                        phaseDur = randomRange(.55, .95);
                    }
                    break;
                }
                case BellyPhase::pause:
                    targetLook = bellySide * .26f;
                    biteChomp = 0.0f;
                    // Prey-twitch reactivity: a little wiggle during a freeze triggers an immediate nibble or kick!
                    if ((phaseT > .18 && std::hypot(m.handDelta.x(), m.handDelta.y()) > 4.0) ||
                        phaseT >= phaseDur) {
                        phaseT = 0;
                        if (nextPauseToBite) {
                            bellyPhase = BellyPhase::bite;
                            phaseDur = randomRange(.48, .66);
                            biteAt = t;
                            m.biteAt = t;
                            out.playBite = true;
                        } else {
                            bellyPhase = BellyPhase::kickBurst;
                            phaseDur = randomRange(.50, .85);
                        }
                        nextPauseToBite = !nextPauseToBite;
                    }
                    break;
                case BellyPhase::bite: {
                    float p = clamp01(float(phaseT / std::max(.05, phaseDur)));
                    biteChomp = smooth(p / .22f) * (1.0f - smooth((p - .68f) / .32f));
                    targetKick = .25f * sin(PI * p);
                    kickPhase += float(dt) * 14.0f;
                    if (phaseT >= phaseDur) {
                        phaseT = 0;
                        if (randomRange(0, 1) < .5) {
                            bellyPhase = BellyPhase::kickBurst;
                            phaseDur = randomRange(.42, .70);
                        } else {
                            bellyPhase = BellyPhase::pause;
                            phaseDur = randomRange(.55, .90);
                        }
                    }
                    break;
                }
                }
                kickEnv += (targetKick - kickEnv) * float(1 - std::exp(-12.0 * dt));
                pauseLook += (targetLook - pauseLook) * float(1 - std::exp(-9.0 * dt));
            }
        } else {
            // Check gentle head petting (directional lean & bliss).
            bool onHead = !petBlocked && smoothSpeed < 160.0 && dHead <= headRadius && dHead <= dTorso * 1.15;
            if (onHead && handSpd > 14.0 && handSpd < 920.0) {
                if (!headPetting && t >= purrSoundCooldown) {
                    out.playPurr = true;
                    purrSoundCooldown = t + 3.2;
                }
                headPetting = true;
                headPetHold = .65;
            }
            if (headPetting) {
                if (petBlocked || dHead > headRadius * 1.25 || dTorso < dHead * .82 || handSpd >= 1050.0) {
                    headPetting = false;
                    headPetHold = 0;
                } else {
                    headPetHold -= dt;
                    if (headPetHold <= 0)
                        headPetting = false;
                    // Project pointer offset onto the cat's local Left vector in screen space.
                    double vx = m.pos.x() - headScreen.x();
                    double vy = m.pos.y() - headScreen.y();
                    double norm = std::max(1.0, headRadius);
                    double rawLeft = (vx * (-sin(a.heading)) + vy * (-cos(a.heading))) / norm;
                    double rawY = vy / norm; // negative = crown/top of head, positive = chin
                    float targetLeft = clamp(float(rawLeft), -1.0f, 1.0f);
                    float targetY = clamp(float(rawY), -1.0f, 1.0f);
                    petLocalLeft += (targetLeft - petLocalLeft) * float(1 - std::exp(-14.0 * dt));
                    petLocalY += (targetY - petLocalY) * float(1 - std::exp(-14.0 * dt));
                }
            }

            // Check torso belly-trap entry (requires deliberate gentle rubbing/linger, never accidental pass-by).
            bool onTorso = !petBlocked && !headPetting && smoothSpeed < 160.0 &&
                           dTorso <= torsoRadius && dTorso < dHead && t >= bellyCooldown;
            if (onTorso && handSpd < 650.0) {
                bellyCharge += dt * (handSpd > 18.0 ? 1.4 : .75);
                if (bellyCharge >= .30) {
                    bellyPlaying = true;
                    bellyT = 0;
                    bellyPhase = BellyPhase::grapple;
                    phaseT = 0;
                    phaseDur = .42;
                    kickEnv = 0;
                    kickPhase = 0;
                    pauseLook = 0;
                    biteChomp = 0;
                    nextPauseToBite = true;
                    bellySide = cos(a.heading) <= 0 ? 1.0f : -1.0f;
                    float bellyHeading = bellySide > 0 ? -2.96f : -.18f;
                    Pose sample = makeBellyPose(a.pose, bellySide, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
                    QPointF pocketOff = rigPointToScreen(V3(5.0f, 0.0f, 4.0f), sample, bellyHeading, QPointF(), k);
                    bellyTargetCatPos = clampSpot(m.pos - pocketOff);
                    grabAnchor = bellyTargetCatPos + pocketOff;
                    hugOffset = {};
                    escapePull = {};
                    chasing = false;
                    hunt = Hunt::none;
                    huntT = 0;
                    out.playPurr = true;
                    purrSoundCooldown = t + 3.2;
                }
            } else {
                bellyCharge = std::max(0.0, bellyCharge - dt * 1.8);
            }
        }
        m.pettingHead = headPetting;
        m.bellyPlaying = bellyPlaying;

        // Tiger stalk -> butt-wiggle -> pounce (and high-speed rush for ball stalks):
        // - In ball mode: long 5.0-9.5s stalk from afar with slow creeps, freezes, and butt-wiggle, then rush!
        // - In pointer mode: ONLY on a truly quick, far flick (never on casual movement).
        bool interruptHunt = m.held || dragging || curBallGrabbed || ballWrestling || directSpot || clickedLeft ||
                             clickedRight || clickedBoth || newDizzy || newHappy || newVoice || newRoll ||
                             headPetting || bellyPlaying ||
                             a.act == Act::fall || a.act == Act::purr || a.act == Act::roll;
        bool farEnough = playingYarn ? (dist >= 260.0) : (dist > std::max(480.0, gap + 420.0));
        bool sharpFlick = cursorSpeed > 2200.0 || distJump > 260.0;
        bool calmOrReverse = smoothSpeed < 220.0 || (m.catVel.x() * dx + m.catVel.y() * dy) < -50.0 * dist;
        bool ballStalkTrigger = playingYarn && ballAct == BallAct::chase &&
                                (wantBallStalk || smoothSpeed < 220.0);
        if (rushTimer > 0) {
            if (interruptHunt || (playingYarn && dist < targetGap + 24.0)) {
                rushTimer = 0;
                if (interruptHunt) {
                    fromRush = false;
                    dismissStalkProp(m.stalkProp[0], t);
                }
            } else {
                rushTimer = std::max(0.0, rushTimer - dt);
                if (rushTimer <= 0) {
                    fromRush = false;
                    dismissStalkProp(m.stalkProp[0], t);
                }
            }
        }
        if (interruptHunt) {
            hunt = Hunt::none;
            huntT = 0;
            isBallStalk = false;
            if (!ballWrestling)
                dismissStalkProp(m.stalkProp[0], t);
        } else if (hunt == Hunt::none) {
            if (t >= huntCooldown && farEnough && (ballStalkTrigger || (!playingYarn && sharpFlick && calmOrReverse))) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = playingYarn;
                stalkDuration = playingYarn ? randomRange(5.0, 9.5)
                                            : (dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58));
                stalkStepPhase = 0;
                stalkCreepEnv = 0;
                rushTimer = 0;
                fromRush = false;
                m.catVel *= playingYarn ? .20 : .25;
                chasing = true;
                if (isBallStalk)
                    beginStalkProp(m.stalkProp[0], lastPropKind, m.catPos, curBall, k, t, viewW, viewH);
            }
        } else if (hunt == Hunt::stalk) {
            huntT += dt;
            if (isBallStalk) {
                double wiggleStart = std::max(.4, stalkDuration - 1.35);
                if (dist < 85.0) {
                    huntT = stalkDuration;
                } else if (dist < 165.0 && huntT < wiggleStart) {
                    huntT = wiggleStart;
                }
            } else if (dist < gap + 85.0) {
                hunt = Hunt::none;
                huntT = 0;
                dismissStalkProp(m.stalkProp[0], t);
            }
            if (hunt == Hunt::stalk && huntT >= stalkDuration) {
                hunt = Hunt::pounce;
                huntT = 0;
                huntCooldown = t + .15;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                if (isBallStalk) {
                    rushTimer = 2.2;
                    fromRush = true;
                    batCooldown = 0;
                    m.catVel = QPointF(ux * 820.0, uy * 820.0);
                } else {
                    m.catVel = QPointF(ux * 680.0, uy * 680.0);
                }
            }
        } else if (hunt == Hunt::pounce) {
            huntT += dt;
            double pounceDur = isBallStalk ? .26 : .24;
            if (!playingYarn && t >= huntCooldown && farEnough && distJump > 260.0) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = false;
                stalkDuration = dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58);
                m.catVel *= .25;
            } else if (huntT >= pounceDur || dist < (playingYarn ? targetGap + 20.0 : gap + 20.0)) {
                hunt = Hunt::none;
                huntCooldown = t + (playingYarn ? 1.4 : .12);
                isBallStalk = false;
            }
        }

        // Chasing hysteresis: start running past targetGap + 12, settle smoothly inside targetGap + 4.
        double startThresh = directSpot ? 12.0 : (m.leftDown ? 10.0 : targetGap + 12.0);
        double stopThresh = directSpot ? 4.0 : (m.leftDown ? 4.0 : targetGap + 4.0);
        if (hunt != Hunt::none || bellyPlaying || ballWrestling || headPetting || dist > startThresh)
            chasing = (hunt != Hunt::none) || (!bellyPlaying && !ballWrestling && !headPetting && dist > startThresh);
        else if (dist <= stopThresh && smoothSpeed < 22.0)
            chasing = false;

        // Compute goal point behind the focus point so the cat never stands on top of the pointer.
        QPointF goal = m.catPos;
        if (directSpot) {
            goal = focus;
        } else if (dist > targetGap + 2.0) {
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            goal = clampSpot(QPointF(focus.x() - ux * targetGap, focus.y() - uy * targetGap));
        }

        double ex = goal.x() - m.catPos.x();
        double ey = goal.y() - m.catPos.y();
        double err = std::hypot(ex, ey);

        // Heading: face the target while stalking/chasing; lock side profile during belly-play or ball wrestling.
        bool locked = (a.act == Act::fall || a.act == Act::purr) && !isFinished(a);
        if ((bellyPlaying || ballWrestling) && !locked) {
            float side = bellyPlaying ? bellySide : ballWrestleSide;
            wanted = side > 0 ? -2.96f : -.18f;
        } else if ((hunt != Hunt::none || (chasing && err > 6.0)) && !locked) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (playingYarn && dist > 1.0 && !locked) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (!m.held && a.act != Act::fall && a.act != Act::purr && idleTime > .35) {
            wanted = cos(wanted) <= 0 ? -2.35f : -.8f;
        }
        if (!locked) {
            float turn = wrapAngle(wanted - a.heading);
            // Turn around through the front so the face stays in view.
            if (abs(turn) > 2.2f && sin(wanted) < .4f && sin(a.heading + turn / 2) > .1f)
                turn -= turn > 0 ? 2 * PI : -2 * PI;
            float turnRateLimit = (bellyPlaying || ballWrestling) ? 9.5f : ((m.leftDown || hunt != Hunt::none) ? 15.0f : 11.0f);
            float turnGain = (bellyPlaying || ballWrestling) ? 9.5f : ((m.leftDown || hunt != Hunt::none) ? 15.0f : 10.0f);
            float maxTurn = float(dt) * turnRateLimit;
            float stepAng = clamp(turn * float(1 - std::exp(-turnGain * dt)), -maxTurn, maxTurn);
            a.heading = wrapAngle(a.heading + stepAng);
            a.turnRate += (stepAng / float(dt) - a.turnRate) * float(1 - std::exp(-18 * dt));
        } else {
            a.turnRate = 0;
        }

        // Critically-damped spring pursuit with smooth acceleration & speed cap.
        // Busy spinning or purring: stay put, but glide along if the pointer leaves far away.
        double pullIn = locked ? std::max(0.0, 1.0 - 90.0 / std::max(err, 1.0)) : 1.0;
        if (hunt == Hunt::stalk) {
            double creepSpeed = 12.0;
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            StalkProp &sp = m.stalkProp[0];
            bool coverHide = isBallStalk && sp.active && (sp.kind == 1 || sp.kind == 2 || sp.kind == 3 || sp.kind == 6);
            double wiggleStart = std::max(.4, stalkDuration - 1.35);
            if (isBallStalk) {
                if (coverHide && huntT < wiggleStart * .55) {
                    double perpX = -uy, perpY = ux;
                    double peek = sin(huntT * 1.9) * 8.0 * k;
                    QPointF hidePt = clampSpot(sp.pos + QPointF(-ux * 14.0 * k + perpX * peek,
                                                                -10.0 * k + perpY * peek));
                    m.catVel = (hidePt - m.catPos) * 4.0;
                    m.catPos = clampSpot(m.catPos + m.catVel * dt);
                    stalkStepPhase += float(dt) * .6f;
                    stalkCreepEnv += (.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                    sp.wiggle = .25 * sin(huntT * 2.5);
                } else if (huntT < wiggleStart) {
                    double cycle = std::fmod(huntT, 2.2);
                    double creepGate = cycle < .90
                                           ? smooth(float(cycle / .12)) * (1.0 - smooth(float((cycle - .78) / .12)))
                                           : 0.0;
                    creepSpeed = 38.0 * creepGate;
                    stalkStepPhase += float(dt) * float(creepGate * 4.8);
                    stalkCreepEnv += (float(creepGate) - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                    QPointF desiredVel(ux * creepSpeed, uy * creepSpeed);
                    m.catVel += (desiredVel - m.catVel) * (1 - std::exp(-12.0 * dt));
                    m.catPos = clampSpot(m.catPos + m.catVel * dt);
                    if (sp.active)
                        sp.wiggle = sp.kind == 5 ? std::clamp(huntT / std::max(.5, stalkDuration), 0.0, 1.0)
                                                 : (.18 * creepGate * sin(huntT * 8.0));
                } else {
                    creepSpeed = 0.0;
                    stalkCreepEnv += (0.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                    QPointF desiredVel(0, 0);
                    m.catVel += (desiredVel - m.catVel) * (1 - std::exp(-12.0 * dt));
                    m.catPos = clampSpot(m.catPos + m.catVel * dt);
                    float wr = smooth(float((huntT - wiggleStart) / .35));
                    if (sp.active)
                        sp.wiggle = sp.kind == 5 ? (0.85 + 0.15 * wr) : (wr * sin(huntT * 18.0));
                }
                if (sp.active && sp.kind == 4) {
                    sp.pos = m.catPos + QPointF(0, 6.0 * k);
                    sp.creepLift = stalkCreepEnv;
                } else if (sp.active && sp.kind == 5) {
                    sp.aimFrom = m.catPos + QPointF(ux * 14.0 * k, -18.0 * k);
                    sp.aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                    sp.pos = sp.aimTo;
                }
            } else {
                double creepFrac = huntT / std::max(.05, stalkDuration);
                creepSpeed = creepFrac < .32 ? 54.0 : 12.0;
                QPointF desiredVel(ux * creepSpeed, uy * creepSpeed);
                m.catVel += (desiredVel - m.catVel) * (1 - std::exp(-12.0 * dt));
                m.catPos = clampSpot(m.catPos + m.catVel * dt);
            }
            double spd = std::hypot(m.catVel.x(), m.catVel.y());
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = 0.0f;
        } else if (bellyPlaying || ballWrestling || headPetting) {
            if (bellyPlaying || ballWrestling) {
                QPointF targetCat = bellyPlaying ? bellyTargetCatPos : ballWrestleCatPos;
                m.catPos = clampSpot(m.catPos + (targetCat - m.catPos) * (1 - std::exp(-10.0 * dt)));
                m.catVel = {};
                smoothSpeed = 0;
            } else {
                m.catVel *= std::exp(-16 * dt);
                if (std::hypot(m.catVel.x(), m.catVel.y()) < 3.0)
                    m.catVel = {};
                smoothSpeed += (std::hypot(m.catVel.x(), m.catVel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
            }
            a.push = 0.0f;
        } else if (pullIn > 0 && (chasing || err > 6.0 || smoothSpeed > 8.0)) {
            bool rushing = hunt == Hunt::pounce || rushTimer > 0;
            bool roamingNow = playingYarn && ballAct == BallAct::roam;
            double omega = rushing ? 12.0
                                   : (dragging ? 13.0
                                               : (roamingNow ? 4.2
                                                             : (directSpot ? 4.8 : (playingYarn ? 6.8 : 7.2))));
            double vmax = rushing ? 1850.0
                                  : (dragging ? 1500.0
                                              : (roamingNow ? 190.0
                                                            : (directSpot ? 220.0 : (dist > 450.0 ? 1450.0 : 950.0))));
            double amax = rushing ? 16000.0
                                  : (dragging ? 9500.0
                                              : (roamingNow ? 1000.0 : (directSpot ? 1200.0 : 4600.0)));
            double ax = omega * omega * ex - 2.0 * omega * m.catVel.x();
            double ay = omega * omega * ey - 2.0 * omega * m.catVel.y();
            double am = std::hypot(ax, ay);
            if (am > amax) {
                ax *= amax / am;
                ay *= amax / am;
            }
            m.catVel.rx() += ax * dt * pullIn;
            m.catVel.ry() += ay * dt * pullIn;
            double spd = std::hypot(m.catVel.x(), m.catVel.y());
            if (spd > vmax) {
                m.catVel *= vmax / spd;
                spd = vmax;
            }
            m.catPos = clampSpot(m.catPos + m.catVel * dt);
            if (err < 2.5 && spd < 12.0) {
                m.catVel = {};
                spd = 0;
            }
            double accel = (spd - smoothSpeed) / dt;
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
            if (rushing && m.stalkProp[0].active && m.stalkProp[0].kind == 5) {
                double ux = dx / std::max(dist, 1e-4);
                m.stalkProp[0].aimFrom = m.catPos + QPointF(ux * 14.0 * k, -18.0 * k);
                m.stalkProp[0].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                m.stalkProp[0].pos = m.stalkProp[0].aimTo;
                m.stalkProp[0].wiggle = 1.0;
            }
        } else {
            m.catVel *= std::exp(-16 * dt);
            if (std::hypot(m.catVel.x(), m.catVel.y()) < 4.0)
                m.catVel = {};
            smoothSpeed += (std::hypot(m.catVel.x(), m.catVel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(-smoothSpeed / 600.0), -1.0f, 0.0f);
        }

        double unit = smoothSpeed / k; // rig units per second
        bool moving = unit > 24.0 || (chasing && err > 8.0);
        a.held = m.held;

        // Playful ball interactions: gentle roll/dribble, big launch, tackle-wrestle, then free-roam breaks.
        batCooldown = std::max(0.0, batCooldown - dt);
        bool swattedYarn = false;
        bool pondDab = false;
        if (playingYarn && ballAct == BallAct::pond && m.pond.active && err < 18.0 && smoothSpeed < 22.0) {
            int nearIdx = 0;
            double bestD = 1e9;
            for (int fi = 0; fi < int(m.pond.fish.size()); ++fi) {
                QPointF fp = m.pond.pos + QPointF(m.pond.fish[fi].x, m.pond.fish[fi].y) * m.pond.scale;
                double d = std::hypot(fp.x() - m.catPos.x(), fp.y() - m.catPos.y());
                if (d < bestD) {
                    bestD = d;
                    nearIdx = fi;
                }
            }
            const auto &fish = m.pond.fish[nearIdx];
            QPointF fp = m.pond.pos + QPointF(fish.x, fish.y) * m.pond.scale;
            wanted = float(std::atan2(-(fp.y() - m.catPos.y()) / .62, fp.x() - m.catPos.x()));
            pondDabCooldown -= dt;
            if (pondDabCooldown <= 0 && (bestD < 85.0 * k || pondDabCooldown <= -.8)) {
                pondDab = true;
                pawRight = !pawRight;
                m.pond.addRipple(fish.x, fish.y, t, 36.0, true);
                out.pondSplash = true;
                pondDabCooldown = randomRange(1.3, 2.3);
            }
        }
        if (playingYarn && !curBallGrabbed && ballAct == BallAct::chase && hunt != Hunt::stalk &&
            dist < targetGap + 20.0 && curBallZ < 32.0 && (batCooldown <= 0 || fromRush)) {
            double r = randomRange(0.0, 1.0);
            bool hitFromRush = fromRush;
            fromRush = false;
            rushTimer = 0;
            dismissStalkProp(m.stalkProp[0], t);
            if ((hitFromRush && curBallZ < 28.0 && ballSpd < 300.0 && r < .45) ||
                (!hitFromRush && ballSpd < 220.0 && r < .22)) {
                ballAct = BallAct::wrestle;
                ballActT = 0;
                ballActDur = randomRange(1.4, 2.1);
                ballBatsInRow = 0;
                chaseTimer = 0;
                kickEnv = 0;
                kickPhase = 0;
                pauseLook = 0;
                biteChomp = 0;
                ballWrestleSide = cos(a.heading) <= 0 ? 1.0f : -1.0f;
                float bh = ballWrestleSide > 0 ? -2.96f : -.18f;
                Pose sample = makeBellyPose(a.pose, ballWrestleSide, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
                QPointF pocketOff = rigPointToScreen(V3(5.0f, 0.0f, 4.0f), sample, bh, QPointF(), k);
                ballWrestleCatPos = clampSpot(curBall - pocketOff);
                ballWrestling = true;
                chasing = false;
                hunt = Hunt::none;
            } else {
                swattedYarn = true;
                pawRight = !pawRight;
                double bx = curBall.x() - m.catPos.x();
                double by = curBall.y() - m.catPos.y();
                double bl = std::max(1.0, std::hypot(bx, by));
                out.batYarn = true;
                out.batBallIdx = targetBallIdx;
                out.batDir = QPointF(bx / bl, by / bl);
                if (!hitFromRush && r < .70) {
                    out.batStyle = 1; // gentle dribble/roll
                    batCooldown = randomRange(.55, .95);
                } else {
                    out.batStyle = 2; // big playful launch
                    batCooldown = randomRange(1.0, 1.8);
                }
                ballBatsInRow++;
                if (ballBatsInRow >= chaseBurstLimit)
                    enterRoam(5.0, 9.0);
            }
        }

        // Pick the move, most urgent first (matching upstream Follower.cs).
        float runThreshold = a.act == Act::run ? 175.0f : 235.0f;
        if (newDizzy && !headPetting && !bellyPlaying) {
            a.heading = cos(a.heading) <= 0 ? -2.75f : -.4f;
            wanted = a.heading;
            a.play(Act::fall, true);
        } else if (clickedLeft) {
            a.play(Act::leftPaw, true);
        } else if (clickedRight) {
            a.play(Act::rightPaw, true);
        } else if (clickedBoth) {
            a.play(Act::bothPaws, true);
        } else if (swattedYarn || pondDab) {
            a.play(pawRight ? Act::rightPaw : Act::leftPaw, true);
        } else if (dragging) {
            a.play(Act::drag);
        } else if (newVoice) {
            bool again = a.act == Act::meow;
            a.play(Act::meow, true);
            if (again)
                a.step(.13f);
        } else if (newHappy && !headPetting && !bellyPlaying) {
            a.play(Act::purr, true);
        } else if (hasDuration(a.act) && !isFinished(a) &&
                   !(moving && (a.act == Act::stretch || a.act == Act::wake) && dist > 110 * k)) {
            // Let the active one-shot move play out naturally.
        } else if (newRoll || (t - m.roll < .32 && a.act == Act::roll)) {
            a.play(Act::roll);
        } else if (hunt == Hunt::stalk) {
            a.play(Act::idle);
        } else if (hunt == Hunt::pounce || rushTimer > 0) {
            a.play(Act::run);
        } else if (bellyPlaying || ballWrestling || headPetting) {
            a.play(Act::idle);
        } else if (moving) {
            if (a.act == Act::sleep && a.t > 1.5f && dist < 110 * k)
                a.play(Act::wake, true);
            else
                a.play(unit > runThreshold ? Act::run : Act::walk);
        } else if (playingYarn && (ballAct == BallAct::roam || ballAct == BallAct::pond) &&
                   err < 18.0 && smoothSpeed < 16.0) {
            a.play(Act::sit);
        } else if (a.act == Act::sleep && idleTime < .15) {
            a.play(Act::wake, true);
        } else if (!freeRoam && idleTime > sleepAfter) {
            a.play(Act::sleep);
        } else if (t - m.sit < 1.2 || (!freeRoam && idleTime > std::min(5.0, idleSetting * .55))) {
            if (idleTime > nextStretch && idleTime < sleepAfter - 2.0 && !playingYarn) {
                nextStretch = idleTime + randomRange(13, 21);
                a.play(Act::stretch, true);
            } else {
                a.play(Act::sit);
            }
        } else {
            a.play(Act::idle);
        }

        if (a.act == Act::run)
            a.gait = clamp(float(unit / 120.0), 1.9f, 3.6f);
        else
            a.gait = clamp(float(unit / 55.0), 1.1f, 2.6f);
        a.step(float(dt));
        stalkWeight += ((hunt == Hunt::stalk ? 1.0f : 0.0f) - stalkWeight) *
                       float(1 - std::exp(-(hunt == Hunt::stalk ? 16.0 : 14.0) * dt));
        pounceWeight += ((hunt == Hunt::pounce ? 1.0f : 0.0f) - pounceWeight) *
                        float(1 - std::exp(-(hunt == Hunt::pounce ? 20.0 : 12.0) * dt));

        nowT = t;
        typedAt = m.typedAt;
        typeBeat = m.typeBeat;
        questionAt = m.questionAt;
        exclaimAt = m.exclaimAt;
        questionSide = m.questionSide;
        m.catHeading = a.heading;
        bool typingActive = !buddyOn && !freeRoam && !playingYarn && m.typedAt >= 0 && t - m.typedAt < 2.5 &&
                            !moving && hunt == Hunt::none &&
                            !headPetting && !bellyPlaying && !ballWrestling &&
                            a.act != Act::fall && a.act != Act::roll && !dragging;
        bool questionActive = m.questionAt >= 0 && t - m.questionAt < 1.5;
        bool exclaimActive = m.exclaimAt >= 0 && t - m.exclaimAt < 1.1;
        bool bannerActive = m.modeBannerAt >= 0 && t - m.modeBannerAt < 1.6;
        typeWeight += ((typingActive ? 1.0f : 0.0f) - typeWeight) *
                      float(1 - std::exp(-(typingActive ? 18.0 : 11.0) * dt));
        typePulse = m.typedAt >= 0 ? float(std::exp(-std::max(0.0, t - m.typedAt) * 16.0)) : 0.0f;
        headPetWeight += ((headPetting ? 1.0f : 0.0f) - headPetWeight) *
                         float(1 - std::exp(-(headPetting ? 12.0 : 8.0) * dt));
        bellyWeight += ((bellyPlaying ? 1.0f : 0.0f) - bellyWeight) *
                       float(1 - std::exp(-(bellyPlaying ? 7.5 : 8.5) * dt));
        ballWrestleWeight += ((ballWrestling ? 1.0f : 0.0f) - ballWrestleWeight) *
                             float(1 - std::exp(-(ballWrestling ? 7.5 : 8.5) * dt));

        if (bellyPlaying) {
            Pose bp = makeBellyPose(a.pose, bellySide, float(bellyT), kickEnv, kickPhase, biteChomp, pauseLook);
            QPointF hugCenter = rigPointToScreen(V3(5.0f, 0.0f, 4.0f), bp, a.heading, m.catPos, k);
            QPointF jostle(sin(kickPhase) * 2.0 * k * kickEnv - bellySide * biteChomp * 2.5 * k,
                           cos(kickPhase * .8f) * 1.2 * k * kickEnv);
            hugOffset = hugOffset * std::exp(-14.0 * dt) + m.handDelta * .18;
            double hl = std::hypot(hugOffset.x(), hugOffset.y());
            if (hl > 5.0)
                hugOffset *= 5.0 / hl;
            out.tugCursor = true;
            out.tugTarget = hugCenter + jostle + hugOffset;
        } else if (ballWrestling) {
            Pose bp = makeBellyPose(a.pose, ballWrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp, pauseLook);
            out.holdBall = true;
            out.holdBallIdx = targetBallIdx;
            out.ballWrestling = true;
            out.holdBallPos = rigPointToScreen(V3(5.0f, 0.0f, 4.0f), bp, a.heading, m.catPos, k);
        }

        bool anyBallActive = maxBallSpd > 5.0 || m.ballZ > .5 || m.grabbed ||
                             (m.ball2Ready && (m.ball2.z > .5 || m.ball2.grabbed));
        out.stalking = hunt == Hunt::stalk;
        out.pouncing = hunt == Hunt::pounce;
        out.roaming = playingYarn && ballAct == BallAct::roam;
        out.atPond = playingYarn && ballAct == BallAct::pond;
        out.pettingHead = headPetting;
        out.bellyPlaying = bellyPlaying;
        out.asleep = a.act == Act::sleep && a.t > 1.0f && !moving && hunt == Hunt::none &&
                     !typingActive && !questionActive && !exclaimActive && !headPetting &&
                     !bellyPlaying && !ballWrestling;
        out.active = hunt != Hunt::none || rushTimer > 0 || stalkWeight > .02f || pounceWeight > .02f ||
                     moving || dragging || hasDuration(a.act) || a.act == Act::roll || playingYarn ||
                     hasWander || typingActive || questionActive || exclaimActive || bannerActive ||
                     typeWeight > .02f || headPetting || bellyPlaying || ballWrestling ||
                     headPetWeight > .02f || bellyWeight > .02f || ballWrestleWeight > .02f ||
                     anyBallActive || m.stalkProp[0].active || m.pond.active ||
                     idleTime < 2.2 || std::hypot(m.catVel.x(), m.catVel.y()) > 2.0;
        return out;
    }

    RigFrame buildLive(const Style &style) {
        Pose pose = a.pose;
        if (stalkWeight > .01f) {
            float ht = float(huntT);
            float wiggleRamp = 0.0f, wiggle = 0.0f, stride = 0.0f, tailSwish = 0.0f;
            float hindStride = 0.0f;
            if (isBallStalk) {
                float wiggleStart = max(.35f, float(stalkDuration) - 1.35f);
                wiggleRamp = smooth((ht - wiggleStart) / .35f);
                wiggle = sin(ht * 20.0f) * wiggleRamp;
                stride = sin(stalkStepPhase) * stalkCreepEnv * (1.0f - wiggleRamp);
                hindStride = stride * 5.0f;
                tailSwish = .20f * sin(ht * 2.6f) + .35f * sin(ht * 8.0f) * wiggleRamp;
            } else {
                float creepEnd = float(stalkDuration) * .32f;
                wiggleRamp = smooth((ht - creepEnd * .85f) / max(.05f, float(stalkDuration) * .18f));
                wiggle = sin(ht * 21.0f) * wiggleRamp;
                stride = sin(ht * 7.5f) * (1.0f - wiggleRamp);
                tailSwish = .35f * sin(ht * 8.0f);
            }
            Pose sp = pose;
            sp.hip = V3(-19.5f, wiggle * 5.6f, 21.5f + 2.6f * wiggleRamp);
            sp.chest = V3(15.5f, -wiggle * 1.1f, 18.5f);
            sp.head = V3(29.5f, -wiggle * .6f, 29.5f);
            sp.fl = V3(16.0f + stride * 7.0f, 8.0f, 5.0f + max(0.0f, stride) * 2.5f);
            sp.fr = V3(16.0f - stride * 7.0f, -8.0f, 5.0f + max(0.0f, -stride) * 2.5f);
            sp.hl = V3(-15.0f - hindStride, 9.2f + wiggle * 1.3f, 5.0f + max(0.0f, -stride) * 2.0f);
            sp.hr = V3(-15.0f + hindStride, -9.2f + wiggle * 1.3f, 5.0f + max(0.0f, stride) * 2.0f);
            sp.tailBase = V3(-13.0f, 0.0f, -2.0f);
            sp.headYaw = 0.0f;
            sp.headPitch = .04f;
            sp.headRoll = wiggle * .07f;
            sp.earBack = .68f;
            sp.eyeOpen = .56f;
            sp.tailUp = -.04f + .12f * sin(ht * 12.0f);
            sp.tailCurl = .06f;
            sp.tailSide = wiggle * .85f + tailSwish;
            sp.tailSideCurl = .22f * sin(ht * 8.0f - 1.0f);
            sp.tailWave = .24f;
            sp.squash = -.10f - .04f * abs(wiggle);
            pose = mixPose(pose, sp, stalkWeight);
        }
        if (pounceWeight > .01f) {
            float p = clamp01(float(huntT / .24));
            float arc = sin(PI * p);
            Pose pp = pose;
            pp.hip = V3(-20.0f, 0.0f, 27.0f + arc * 6.0f);
            pp.chest = V3(15.0f, 0.0f, 31.0f + arc * 7.0f);
            pp.head = V3(30.0f, 0.0f, 45.0f + arc * 4.0f);
            pp.fl = V3(30.0f, 6.2f, 12.0f);
            pp.fr = V3(30.0f, -6.2f, 12.0f);
            pp.hl = V3(-28.0f, 7.2f, 10.0f);
            pp.hr = V3(-28.0f, -7.2f, 10.0f);
            pp.lift = arc * 20.0f;
            pp.squash = arc * .16f;
            pp.earBack = .85f;
            pp.eyeOpen = .82f;
            pp.tailUp = .28f;
            pp.tailCurl = .02f;
            pose = mixPose(pose, pp, pounceWeight);
        }
        if (hunt == Hunt::none && a.act != Act::fall && a.act != Act::roll) {
            if (typeWeight > .01f) {
                // Bongo-cat posture: sit neatly and alternate tapping front paws onto the mini keyboard.
                Pose tp = pose;
                float hit = typePulse;
                bool tapRight = typeBeat;
                tp.hip = V3(-8.0f, 0.0f, 17.5f);
                tp.chest = V3(5.0f, 0.0f, 34.5f - hit * 1.4f);
                tp.head = V3(12.0f, 0.0f, 55.0f - hit * 1.8f);
                tp.headPitch = .06f - hit * .05f;
                tp.headRoll = (tapRight ? -.08f : .08f) * hit;
                tp.headYaw = (tapRight ? -.10f : .10f);
                tp.eyeOpen = max(pose.eyeOpen, .92f);
                tp.fl = tapRight ? V3(18.0f, 7.2f, 15.0f) : V3(23.0f, 6.2f, 5.5f + (1.0f - hit) * 4.5f);
                tp.fr = tapRight ? V3(23.0f, -6.2f, 5.5f + (1.0f - hit) * 4.5f) : V3(18.0f, -7.2f, 15.0f);
                tp.hl = V3(4.0f, 11.0f, 5.0f);
                tp.hr = V3(4.0f, -11.0f, 5.0f);
                tp.tailBase = V3(-13.0f, 0.0f, -9.0f);
                tp.tailUp = -.05f;
                tp.tailCurl = .10f;
                tp.tailSide = .75f + .18f * sin(float(nowT) * 3.5f);
                tp.tailSideCurl = .24f;
                tp.squash = -.04f * hit;
                pose = mixPose(pose, tp, typeWeight);
            }
            double qt = nowT - questionAt;
            if (questionAt >= 0 && qt < 1.5) {
                float w = smooth(float(qt / .12)) * (1.0f - smooth(float((qt - 1.15) / .35)));
                float dir = questionSide ? 1.0f : -1.0f;
                pose.headRoll += dir * .42f * w;
                pose.head.y -= dir * 4.0f * w;
                pose.headPitch += .10f * w;
                pose.earBack = clamp(pose.earBack - .10f * w, -.15f, 1.0f);
                pose.eyeOpen = max(pose.eyeOpen, 1.0f);
                pose.tailUp += .25f * w;
            }
            double et = nowT - exclaimAt;
            if (exclaimAt >= 0 && et < 1.1) {
                float hp = clamp01(float(et / .32));
                float arc = sin(PI * hp);
                float alert = 1.0f - smooth(float((et - .75) / .35));
                pose.lift += arc * 19.0f;
                pose.squash = clamp(pose.squash + (hp < .55f ? .16f : -.10f) * arc, -.22f, .20f);
                pose.head.z += 5.0f * arc;
                pose.chest.z += 3.5f * arc;
                pose.hip.z += 2.0f * arc;
                pose.earBack = clamp(pose.earBack - .20f * alert, -.15f, 1.0f);
                pose.eyeOpen = 1.0f;
                pose.tailUp = max(pose.tailUp, 1.55f * alert);
                pose.tailCurl *= (1.0f - .75f * alert);
            }
        }
        EyeMode eyeMode = a.eyes();
        if (headPetWeight > .35f && eyeMode == EyeMode::open)
            eyeMode = EyeMode::happy;
        if (headPetWeight > .01f) {
            // Directional head petting: lean, roll, and turn snugly into the hand + purr shiver.
            float w = headPetWeight;
            float purrVib = sin(float(nowT) * 42.0f) * .45f;
            Pose hp = pose;
            hp.head.y += petLocalLeft * 3.8f + purrVib;
            hp.head.z += petLocalY * 2.6f; // push slightly down on top pets, lift into chin pets
            hp.headRoll += -petLocalLeft * .34f;
            hp.headYaw += petLocalLeft * .26f;
            hp.headPitch += petLocalY > 0 ? petLocalY * .26f : petLocalY * .12f;
            hp.earBack = clamp(hp.earBack + .55f, -.15f, 1.0f);
            hp.tailUp = max(hp.tailUp, 1.25f);
            hp.tailSide = sin(float(nowT) * 3.2f) * .38f;
            hp.squash = -.05f;
            pose = mixPose(pose, hp, w);
        }
        if (bellyWeight > .01f) {
            // Side-lying bunny-kick hug pose matching the user's photo: head upright/biting, paws hugging pocket.
            Pose bp = makeBellyPose(pose, bellySide, float(bellyT), kickEnv, kickPhase, biteChomp, pauseLook);
            pose = mixPose(pose, bp, bellyWeight);
            eyeMode = EyeMode::open;
        } else if (ballWrestleWeight > .01f) {
            Pose bp = makeBellyPose(pose, ballWrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp, pauseLook);
            pose = mixPose(pose, bp, ballWrestleWeight);
            eyeMode = EyeMode::open;
        }
        float spinAngle = (a.act == Act::fall && !bellyPlaying && !headPetting && !ballWrestleWeight) ? a.spin() : 0.0f;
        return Rig::Build(pose, style, a.heading + spinAngle, eyeMode, -1, a.time);
    }

    RigFrame buildStill(const Style &style, const Motion &m, double t) {
        a.heading = -2.35f;
        a.turnRate = 0;
        a.push = 0;
        a.gait = 1.75f;
        a.play(m.velocity.isNull() ? Act::idle : Act::walk);
        a.seek(float(t));
        return Rig::Build(a.pose, style, a.heading + a.spin(), a.eyes(), -1, a.time);
    }
};
thread_local Player livePlayer;

/** @brief Build a contrasting coat for the glasses-wearing desk cat (Tuxedo, or Siamese if Cat #1 is tuxedo). */
static Style makeBuddyStyle(const QVariantMap &s) {
    QVariantMap b;
    bool useSiamese = s.value("pattern").toString() == "tuxedo";
    b["animal"] = "cat";
    if (useSiamese) {
        b["pattern"] = "points";
        b["fur"] = "EFE2CC";
        b["fur2"] = "4A382F";
        b["eye"] = "6FB6E8";
        b["pupil"] = "171310";
        b["inner"] = "6B5145";
        b["accessory"] = "collar";
    } else {
        b["pattern"] = "tuxedo";
        b["fur"] = "17181C";
        b["fur2"] = "FBFAF6";
        b["eye"] = "8CCB5E";
        b["pupil"] = "0B0B0B";
        b["inner"] = "E9A7A7";
        b["accessory"] = "bow";
    }
    b["outline"] = "FAFAF7";
    b["accessoryColor"] = "D8392F";
    b["chub"] = 1.0;
    b["head"] = 1.0;
    b["ears"] = 1.0;
    b["tail"] = 1.0;
    b["fluff"] = 1.0;
    b["eyeSize"] = 1.0;
    b["pupilSize"] = .72;
    b["nose"] = true;
    b["whiteOutline"] = s.value("whiteOutline", false);
    return Style(b);
}

/** @brief Draw round matte-dark glasses projected straight onto the head's 3D sphere frame. */
static void drawGlasses(QPainter &p, const RigFrame &frame, float typingGlow) {
    V3 vF(frame.u.headF.x, frame.u.headF.y, frame.u.headF.z);
    if (vF.z <= .15f)
        return;
    V3 vL(frame.u.headL.x, frame.u.headL.y, frame.u.headL.z);
    V3 vU(frame.u.headU.x, frame.u.headU.y, frame.u.headU.z);
    float hcx = frame.u.headC.x, hcy = frame.u.headC.y, R = frame.u.headC.w;
    auto eyeScreen = [&](float sign) {
        float rx = hcx + (vF.x * .94f + vL.x * (sign * .43f) + vU.x * .03f) * R;
        float ry = hcy + (vF.y * .94f + vL.y * (sign * .43f) + vU.y * .03f) * R;
        return QPointF((rx - 120.0) * .64, (101.0 - ry) * .64);
    };
    QPointF eyeL = eyeScreen(-1.0f);
    QPointF eyeR = eyeScreen(1.0f);
    double angDeg = std::atan2(eyeR.y() - eyeL.y(), eyeR.x() - eyeL.x()) * 57.29578;
    double lr = .36 * R * .64;
    double fx = clamp(vF.z, .38f, 1.0f);
    int tintAlpha = int(45.0 + 55.0 * clamp01(typingGlow));

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    // Nose bridge connecting inner rims
    QPointF mid = (eyeL + eyeR) * .5;
    p.setPen(QPen(QColor("#2b211c"), 1.6, Qt::SolidLine, Qt::RoundCap));
    QPointF dir = eyeR - eyeL;
    double dlen = std::max(1.0, std::hypot(dir.x(), dir.y()));
    QPointF u = dir / dlen;
    double gapHalf = std::max(1.2, dlen * .5 - lr * fx * .82);
    p.drawLine(mid - u * gapHalf, mid + u * gapHalf);

    // Draw both round lenses with warm golden-cream screen reflection & glare streak
    for (int i = 0; i < 2; ++i) {
        QPointF c = i == 0 ? eyeL : eyeR;
        p.save();
        p.translate(c);
        p.rotate(angDeg);
        // Short temple stem toward ear
        double side = i == 0 ? -1.0 : 1.0;
        p.setPen(QPen(QColor("#2b211c"), 1.35, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(side * lr * fx, -lr * .15), QPointF(side * (lr * fx + 3.2), -lr * .35));
        // Lens fill & frame
        p.setPen(QPen(QColor("#2b211c"), 1.7));
        p.setBrush(QColor(255, 244, 220, tintAlpha));
        p.drawEllipse(QPointF(), lr * fx, lr);
        // Crisp diagonal glare streak
        p.setPen(QPen(QColor(255, 255, 255, 165), 1.1, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(-lr * fx * .48, -lr * .22), QPointF(-lr * fx * .10, -lr * .60));
        p.restore();
    }
    p.restore();
}

/** @brief Second glasses-wearing cat at its mini desk; types along, spectates Cat #1, or joins play. */
struct BuddyPlayer {
    using Hunt = Player::Hunt;
    using BallAct = Player::BallAct;
    Animator a{};
    double previous = -1, nowT = 0;
    Hunt hunt = Hunt::none;
    BallAct ballAct = BallAct::chase;
    double huntT = 0, stalkDuration = .54, huntCooldown = 0;
    double ballActT = 0, ballActDur = 0, batCooldown = 0;
    double wanderUntil = -1, spectateT = 0, spectateDur = 3.0, nextSpectate = 6.0;
    double typedAt = -10, questionAt = -10, exclaimAt = -10;
    float stalkWeight = 0, pounceWeight = 0, typeWeight = 0, typePulse = 0, wrestleWeight = 0;
    float kickEnv = 0, kickPhase = 0, pauseLook = 0, biteChomp = 0, wrestleSide = 1.0f;
    float spectateYaw = 0, spectateRoll = 0, wanted = -2.35f;
    double smoothSpeed = 0;
    int ballBatsInRow = 0;
    int targetBallIdx = 0;
    int chaseBurstLimit = 2;
    int lastPropKind = 0;
    double chaseTimer = 0, rushTimer = 0, pondDabCooldown = 0;
    double seenThrowAt[2] = {-10, -10};
    bool isBallStalk = false, fromRush = false;
    float stalkStepPhase = 0, stalkCreepEnv = 0;
    QPointF roamTarget{}, pondPerch{};
    bool spectating = false, chasing = false, pawRight = false, typeBeat = false, questionSide = false;
    bool hasWander = false, ballWrestling = false, hasLastDesk = false;
    QPointF wanderTarget{}, wrestleCatPos{}, lastBuddyDesk{};

    void reset() {
        previous = -1;
        hunt = Hunt::none;
        ballAct = BallAct::chase;
        huntT = 0;
        huntCooldown = 0;
        ballActT = 0;
        ballActDur = 0;
        batCooldown = 0;
        wanderUntil = -1;
        spectateT = 0;
        nextSpectate = 6.0;
        typedAt = -10;
        questionAt = -10;
        exclaimAt = -10;
        stalkWeight = 0;
        pounceWeight = 0;
        typeWeight = 0;
        typePulse = 0;
        wrestleWeight = 0;
        kickEnv = 0;
        kickPhase = 0;
        pauseLook = 0;
        biteChomp = 0;
        spectateYaw = 0;
        spectateRoll = 0;
        smoothSpeed = 0;
        ballBatsInRow = 0;
        targetBallIdx = 0;
        chaseBurstLimit = 2;
        lastPropKind = 0;
        chaseTimer = 0;
        rushTimer = 0;
        pondDabCooldown = 0;
        seenThrowAt[0] = -10;
        seenThrowAt[1] = -10;
        isBallStalk = false;
        fromRush = false;
        stalkStepPhase = 0;
        stalkCreepEnv = 0;
        roamTarget = {};
        pondPerch = {};
        spectating = false;
        chasing = false;
        hasWander = false;
        ballWrestling = false;
        hasLastDesk = false;
        lastBuddyDesk = {};
    }

    BuddyStep step(Motion &m, const QVariantMap &s, double t, QSize viewport, int mainWrestleBallIdx) {
        BuddyStep out;
        if (!m.ready)
            return out;
        double dt = previous < 0 ? 1.0 / 60.0 : clamp(t - previous, .001, .05);
        previous = t;
        nowT = t;

        double k = std::max(.3, s.value("size").toDouble() / 64.0);
        double buddySize = s.contains("buddySize") ? s.value("buddySize").toDouble()
                                                   : s.value("size").toDouble() * .88;
        double bk = std::max(.3, buddySize / 64.0);
        double pawReach = 33.0 * .64 * bk;
        double viewW = std::max(260.0, double(viewport.width()));
        double viewH = std::max(220.0, double(viewport.height()));
        double marginX = 46 * bk, marginTop = 64 * bk, marginBottom = 30 * bk;
        auto clampSpot = [&](QPointF q) {
            return QPointF(std::clamp(q.x(), marginX, viewW - marginX),
                           std::clamp(q.y(), marginTop, viewH - marginBottom));
        };

        double minDeskX = std::min(viewW * .5, std::max(marginX, 90.0 * bk));
        double maxDeskX = std::max(minDeskX, viewW - std::max(marginX, 38.0 * bk));
        double minDeskY = std::min(viewH * .5, std::max(marginTop, 56.0 * bk));
        double maxDeskY = std::max(minDeskY, viewH - std::max(marginBottom, 34.0 * bk));
        if (!m.draggingDesk) {
            double rawX = s.contains("buddyX") ? (viewW * s.value("buddyX").toDouble() * .01)
                                               : (viewW - 115.0 * k);
            double rawY = s.contains("buddyY") ? (viewH * s.value("buddyY").toDouble() * .01)
                                               : (viewH - 72.0 * k);
            m.buddyDesk = QPointF(std::clamp(rawX, minDeskX, maxDeskX), std::clamp(rawY, minDeskY, maxDeskY));
        } else {
            m.buddyDesk = QPointF(std::clamp(m.buddyDesk.x(), minDeskX, maxDeskX),
                                  std::clamp(m.buddyDesk.y(), minDeskY, maxDeskY));
        }
        if (m.buddyReady && m.buddyAtDesk && (m.draggingDesk || (hasLastDesk && m.buddyDesk != lastBuddyDesk))) {
            m.buddyPos = m.buddyDesk;
            m.buddyVel = {};
            smoothSpeed = 0;
        }
        lastBuddyDesk = m.buddyDesk;
        hasLastDesk = true;
        if (!m.buddyReady) {
            m.buddyPos = m.buddyDesk;
            m.buddyVel = {};
            m.buddyAtDesk = true;
            m.buddyReady = true;
            wanted = -2.35f;
            a.heading = -2.35f;
            m.buddyHeading = -2.35;
            a.seek(float(t));
            nextSpectate = 5.5 + randomRange(0, 4.0);
        }

        typedAt = m.typedAt;
        typeBeat = m.typeBeat;
        questionAt = m.questionAt;
        exclaimAt = m.exclaimAt;
        questionSide = m.questionSide;

        int nBalls = m.activeBalls();
        targetBallIdx = std::clamp(targetBallIdx, 0, nBalls - 1);
        bool yarnOn = s.value("yarn").toBool();
        bool buddyPlay = s.value("buddyPlay").toBool();
        double mainSpd = std::hypot(m.catVel.x(), m.catVel.y());
        bool typingNow = m.typedAt >= 0 && t - m.typedAt < 2.2;
        bool swattedYarn = false;
        ballWrestling = false;

        auto pickRoamTarget = [&]() {
            QPointF best = clampSpot(QPointF(randomRange(marginX + 50, viewW - marginX - 50),
                                             randomRange(marginTop + 40, viewH - marginBottom - 40)));
            double bestScore = -1.0;
            for (int kTry = 0; kTry < 6; ++kTry) {
                QPointF cand = clampSpot(QPointF(randomRange(marginX + 50, viewW - marginX - 50),
                                                 randomRange(marginTop + 40, viewH - marginBottom - 40)));
                double minDist = 1e9;
                for (int i = 0; i < nBalls; ++i) {
                    QPointF bp = m.ballPos(i);
                    minDist = std::min(minDist, std::hypot(cand.x() - bp.x(), cand.y() - bp.y()));
                }
                double score = minDist >= 380.0 ? (380.0 + randomRange(0, 120.0)) : minDist;
                if (score > bestScore) {
                    bestScore = score;
                    best = cand;
                }
            }
            return best;
        };
        auto pickTargetBall = [&](int avoidIdx, int preferDifferentFrom) {
            std::vector<int> farBalls, freeBalls;
            for (int i = 0; i < nBalls; ++i) {
                if (m.ballGrabbed(i) || i == avoidIdx)
                    continue;
                freeBalls.push_back(i);
                QPointF bp = m.ballPos(i);
                if (std::hypot(bp.x() - m.buddyPos.x(), bp.y() - m.buddyPos.y()) >= 260.0)
                    farBalls.push_back(i);
            }
            const auto &pool = !farBalls.empty() ? farBalls : (!freeBalls.empty() ? freeBalls : std::vector<int>{0});
            if (pool.size() == 1)
                return pool[0];
            if (preferDifferentFrom >= 0 && randomRange(0, 1) < .70) {
                std::vector<int> others;
                for (int idx : pool)
                    if (idx != preferDifferentFrom)
                        others.push_back(idx);
                if (!others.empty())
                    return others[int(randomRange(0, double(others.size()))) % int(others.size())];
            }
            return pool[int(randomRange(0, double(pool.size()))) % int(pool.size())];
        };
        auto enterRoam = [&](double minDur, double maxDur) {
            ballAct = BallAct::roam;
            roamTarget = pickRoamTarget();
            ballActT = 0;
            ballActDur = randomRange(minDur, maxDur);
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            Player::dismissStalkProp(m.stalkProp[1], t);
        };
        auto enterPond = [&]() {
            if (!m.pond.active)
                m.pond.spawn(Player::pickPondCenter(m.buddyDesk, viewW, viewH), t, std::clamp(bk, .75, 1.35));
            m.pond.fadeOutAt = -10;
            m.pond.lastVisitorAt = t;
            pondPerch = clampSpot(Player::pickPondPerch(m.pond, true, bk));
            ballAct = BallAct::pond;
            ballActT = 0;
            ballActDur = randomRange(6.5, 11.0);
            pondDabCooldown = randomRange(1.0, 1.8);
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            Player::dismissStalkProp(m.stalkProp[1], t);
        };
        Player::tickStalkProp(m.stalkProp[1], t);
        if (!buddyPlay || !yarnOn)
            Player::dismissStalkProp(m.stalkProp[1], t);

        bool justSawThrow = false;
        for (int i = 0; i < nBalls; ++i) {
            double ta = m.ballThrownTime(i);
            if (ta >= 0 && ta > seenThrowAt[i]) {
                seenThrowAt[i] = ta;
                if (buddyPlay && yarnOn && t - ta < .85 && ballAct != BallAct::wrestle && i != mainWrestleBallIdx) {
                    targetBallIdx = i;
                    ballAct = BallAct::chase;
                    ballActT = 0;
                    chaseTimer = 0;
                    ballBatsInRow = 0;
                    rushTimer = 0;
                    fromRush = false;
                    huntCooldown = std::min(huntCooldown, t);
                    justSawThrow = true;
                }
            }
        }

        // If Cat #1 is wrestling our target ball, switch to the other free ball when available.
        bool watchingMain = false;
        if (buddyPlay && yarnOn && mainWrestleBallIdx >= 0 && ballAct != BallAct::wrestle &&
            targetBallIdx == mainWrestleBallIdx) {
            int other = (nBalls > 1) ? (1 - mainWrestleBallIdx) : -1;
            if (other >= 0 && !m.ballGrabbed(other))
                targetBallIdx = other;
            else
                watchingMain = true;
        }
        QPointF curBall = m.ballPos(targetBallIdx);
        QPointF curBallVel = m.ballVel(targetBallIdx);
        double curBallZ = m.ballHeight(targetBallIdx);
        bool curBallGrabbed = m.ballGrabbed(targetBallIdx);
        double ballSpd = std::hypot(curBallVel.x(), curBallVel.y());

        QPointF focus = m.buddyDesk;
        double targetGap = 0;
        bool directSpot = true;
        bool wantBallStalk = justSawThrow;
        bool deskMode = !buddyPlay;
        bool deskActiveTyping = false;

        if (deskMode) {
            hunt = Hunt::none;
            huntT = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            hasWander = false;
            double dDesk = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
            if (dDesk > (m.buddyAtDesk ? 18.0 : 12.0)) {
                m.buddyAtDesk = false;
                spectating = false;
                focus = m.buddyDesk;
                directSpot = true;
            } else {
                m.buddyAtDesk = true;
                m.buddyPos = m.buddyDesk;
                m.buddyVel = {};
                smoothSpeed = 0;
                if (typingNow) {
                    spectating = false;
                    spectateT = 0;
                    deskActiveTyping = true;
                    nextSpectate = std::max(nextSpectate, t + 3.0);
                } else if (m.typedAt < 0 || t - m.typedAt > 1.2) {
                    bool excitingBall = false;
                    if (yarnOn) {
                        for (int i = 0; i < nBalls; ++i) {
                            QPointF bv = m.ballVel(i);
                            QPointF bp = m.ballPos(i);
                            if (std::hypot(bv.x(), bv.y()) > 260.0 &&
                                std::hypot(bp.x() - m.buddyDesk.x(), bp.y() - m.buddyDesk.y()) < 460.0)
                                excitingBall = true;
                        }
                    }
                    bool exciting = mainSpd > 360.0 || excitingBall;
                    if (!spectating && (t >= nextSpectate || (exciting && t >= nextSpectate - 3.5))) {
                        spectating = true;
                        spectateT = 0;
                        spectateDur = randomRange(2.4, 4.2);
                    }
                    if (spectating) {
                        spectateT += dt;
                        if (spectateT >= spectateDur) {
                            spectating = false;
                            nextSpectate = t + randomRange(5.0, 10.5);
                        }
                    }
                }
            }
        } else {
            m.buddyAtDesk = false;
            spectating = false;
            if (yarnOn) {
                if (curBallGrabbed) {
                    if (nBalls > 1 && !m.ballGrabbed(1 - targetBallIdx) &&
                        (1 - targetBallIdx) != mainWrestleBallIdx && ballAct == BallAct::chase) {
                        targetBallIdx = 1 - targetBallIdx;
                        curBall = m.ballPos(targetBallIdx);
                        curBallVel = m.ballVel(targetBallIdx);
                        curBallZ = m.ballHeight(targetBallIdx);
                        curBallGrabbed = false;
                        ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
                    } else {
                        ballAct = BallAct::chase;
                        ballActT = 0;
                        rushTimer = 0;
                        fromRush = false;
                        focus = clampSpot(curBall);
                        targetGap = std::max(100.0, 110.0 * bk);
                        directSpot = false;
                    }
                }
                if (!curBallGrabbed && watchingMain) {
                    focus = clampSpot(m.catPos);
                    targetGap = 135.0 * k;
                    directSpot = false;
                } else if (!curBallGrabbed && ballAct == BallAct::wrestle) {
                    ballWrestling = true;
                    focus = clampSpot(curBall);
                    directSpot = true;
                    ballActT += dt;
                    float wp = clamp01(float(ballActT / std::max(.05, ballActDur)));
                    float burst = sin(PI * wp);
                    kickEnv += (burst - kickEnv) * float(1 - std::exp(-12.0 * dt));
                    kickPhase += float(dt) * (15.5f + 7.5f * burst);
                    pauseLook += (0.0f - pauseLook) * float(1 - std::exp(-9.0 * dt));
                    biteChomp = wp > .35f && wp < .68f
                                    ? smooth((wp - .35f) / .10f) * (1.0f - smooth((wp - .58f) / .10f))
                                    : 0.0f;
                    if (ballActT >= ballActDur) {
                        out.batYarn = true;
                        out.batBallIdx = targetBallIdx;
                        out.batStyle = 3;
                        QPointF kickDir(-wrestleSide, (randomRange(0, 1) - .5) * .6);
                        double kl = std::max(1e-4, std::hypot(kickDir.x(), kickDir.y()));
                        out.batDir = kickDir / kl;
                        batCooldown = .9;
                        ballWrestling = false;
                        enterRoam(4.5, 8.0);
                    }
                } else if (!curBallGrabbed && ballAct == BallAct::pond) {
                    if (!m.pond.active) {
                        enterRoam(4.5, 8.0);
                        focus = roamTarget;
                        targetGap = 0;
                        directSpot = true;
                    } else {
                        m.pond.lastVisitorAt = t;
                        m.pond.fadeOutAt = -10;
                        focus = pondPerch;
                        targetGap = 0;
                        directSpot = true;
                        ballActT += dt;
                        if (ballActT >= ballActDur) {
                            enterRoam(4.5, 8.0);
                            focus = roamTarget;
                        }
                    }
                } else if (!curBallGrabbed && ballAct == BallAct::roam) {
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                    ballActT += dt;
                    if (ballActT >= ballActDur) {
                        double pondChance = m.pond.active ? .55 : .38;
                        if (randomRange(0, 1) < pondChance) {
                            enterPond();
                            focus = pondPerch;
                        } else {
                            int nextIdx = pickTargetBall(mainWrestleBallIdx, targetBallIdx);
                            QPointF nb = m.ballPos(nextIdx);
                            double nd = std::hypot(nb.x() - m.buddyPos.x(), nb.y() - m.buddyPos.y());
                            if (nd < 260.0 && randomRange(0, 1) < .50) {
                                enterRoam(4.0, 7.0);
                            } else {
                                targetBallIdx = nextIdx;
                                curBall = nb;
                                curBallVel = m.ballVel(targetBallIdx);
                                curBallZ = m.ballHeight(targetBallIdx);
                                curBallGrabbed = m.ballGrabbed(targetBallIdx);
                                ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
                                ballAct = BallAct::chase;
                                ballActT = 0;
                                chaseTimer = 0;
                                ballBatsInRow = 0;
                                chaseBurstLimit = randomRange(0, 1) < .55 ? 2 : 3;
                                huntCooldown = std::min(huntCooldown, t);
                                wantBallStalk = true;
                                focus = clampSpot(curBall);
                                targetGap = pawReach + 12.0;
                                directSpot = false;
                            }
                        }
                    }
                } else if (!curBallGrabbed) {
                    if (hunt == Hunt::none && rushTimer <= 0)
                        chaseTimer += dt;
                    if (hunt == Hunt::none && rushTimer <= 0 && chaseTimer >= 6.0) {
                        enterRoam(5.0, 9.0);
                        focus = roamTarget;
                        targetGap = 0;
                        directSpot = true;
                    } else {
                        focus = clampSpot(curBall);
                        targetGap = pawReach + 12.0;
                        directSpot = false;
                    }
                }
            } else {
                ballAct = BallAct::chase;
                if (!hasWander || t >= wanderUntil) {
                    double ang = randomRange(0, 2 * PI);
                    double rad = randomRange(90, 240);
                    QPointF around = m.catReady ? m.catPos : QPointF(viewW * .5, viewH * .5);
                    wanderTarget = clampSpot(around + QPointF(std::cos(ang) * rad, std::sin(ang) * rad * .7));
                    hasWander = true;
                    wanderUntil = t + randomRange(4.0, 8.0);
                }
                focus = wanderTarget;
                targetGap = 0;
                directSpot = true;
            }
        }

        double dx = focus.x() - m.buddyPos.x();
        double dy = focus.y() - m.buddyPos.y();
        double dist = std::hypot(dx, dy);

        // Long 5.0-9.5s stalk from afar -> coiled butt-wiggle -> explosive rush in Play mode
        bool canBallStalk = buddyPlay && yarnOn && !curBallGrabbed && !watchingMain && !ballWrestling &&
                            ballAct == BallAct::chase;
        if (rushTimer > 0) {
            if (!canBallStalk || dist < targetGap + 24.0) {
                rushTimer = 0;
                if (!canBallStalk) {
                    fromRush = false;
                    Player::dismissStalkProp(m.stalkProp[1], t);
                }
            } else {
                rushTimer = std::max(0.0, rushTimer - dt);
                if (rushTimer <= 0) {
                    fromRush = false;
                    Player::dismissStalkProp(m.stalkProp[1], t);
                }
            }
        }
        if (!canBallStalk) {
            if (hunt != Hunt::none) {
                hunt = Hunt::none;
                huntT = 0;
                isBallStalk = false;
            }
            if (!ballWrestling)
                Player::dismissStalkProp(m.stalkProp[1], t);
        } else if (hunt == Hunt::none) {
            if (t >= huntCooldown && dist >= 260.0 && (wantBallStalk || smoothSpeed < 220.0)) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = true;
                stalkDuration = randomRange(5.0, 9.5);
                stalkStepPhase = 0;
                stalkCreepEnv = 0;
                rushTimer = 0;
                fromRush = false;
                m.buddyVel *= .20;
                chasing = true;
                Player::beginStalkProp(m.stalkProp[1], lastPropKind, m.buddyPos, curBall, bk, t, viewW, viewH);
            }
        } else if (hunt == Hunt::stalk) {
            huntT += dt;
            double wiggleStart = std::max(.4, stalkDuration - 1.35);
            if (dist < 85.0) {
                huntT = stalkDuration;
            } else if (dist < 165.0 && huntT < wiggleStart) {
                huntT = wiggleStart;
            }
            if (huntT >= stalkDuration) {
                hunt = Hunt::pounce;
                huntT = 0;
                huntCooldown = t + .15;
                rushTimer = 2.2;
                fromRush = true;
                batCooldown = 0;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                m.buddyVel = QPointF(ux * 780.0, uy * 780.0);
            }
        } else if (hunt == Hunt::pounce) {
            huntT += dt;
            if (huntT >= .26 || dist < targetGap + 20.0) {
                hunt = Hunt::none;
                huntCooldown = t + 1.4;
                isBallStalk = false;
            }
        }

        if (m.buddyAtDesk) {
            chasing = false;
            float lookYaw = 0.0f, lookRoll = 0.0f;
            if (spectating) {
                QPointF lookAt = m.catPos;
                if (yarnOn) {
                    double bestMetric = 0.0;
                    for (int i = 0; i < nBalls; ++i) {
                        QPointF bv = m.ballVel(i);
                        QPointF bp = m.ballPos(i);
                        double bs = std::hypot(bv.x(), bv.y());
                        double bd = std::hypot(bp.x() - m.buddyDesk.x(), bp.y() - m.buddyDesk.y());
                        if (bs > 260.0 && bd < 460.0 && bs > bestMetric) {
                            bestMetric = bs;
                            lookAt = bp;
                        }
                    }
                }
                double ldx = lookAt.x() - m.buddyPos.x();
                double ldy = lookAt.y() - m.buddyPos.y();
                float toTarget = float(std::atan2(-ldy / .62, ldx));
                // Turn body partway toward Cat #1 from the desk
                wanted = -2.35f + clamp(wrapAngle(toTarget + 2.35f), -.55f, .95f);
                lookYaw = clamp(wrapAngle(toTarget - a.heading), -.75f, .75f);
                lookRoll = (ldx < 0 ? .14f : -.14f);
            } else {
                wanted = -2.35f;
            }
            spectateYaw += (lookYaw - spectateYaw) * float(1 - std::exp(-7.0 * dt));
            spectateRoll += (lookRoll - spectateRoll) * float(1 - std::exp(-10.0 * dt));
            float turn = wrapAngle(wanted - a.heading);
            float stepAng = clamp(turn * float(1 - std::exp(-7.5 * dt)), -7.5f * float(dt), 7.5f * float(dt));
            a.heading = wrapAngle(a.heading + stepAng);
            a.turnRate += (stepAng / float(dt) - a.turnRate) * float(1 - std::exp(-14 * dt));
            a.push = 0;
        } else {
            spectateYaw += (0.0f - spectateYaw) * float(1 - std::exp(-10.0 * dt));
            spectateRoll += (0.0f - spectateRoll) * float(1 - std::exp(-10.0 * dt));
            double startThresh = directSpot ? 12.0 : targetGap + 12.0;
            double stopThresh = directSpot ? 4.0 : targetGap + 4.0;
            if (hunt != Hunt::none || (!ballWrestling && dist > startThresh))
                chasing = true;
            else if (ballWrestling || (dist <= stopThresh && smoothSpeed < 22.0))
                chasing = false;

            QPointF goal = m.buddyPos;
            if (directSpot) {
                goal = focus;
            } else if (dist > targetGap + 2.0) {
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                goal = clampSpot(QPointF(focus.x() - ux * targetGap, focus.y() - uy * targetGap));
            }
            double ex = goal.x() - m.buddyPos.x();
            double ey = goal.y() - m.buddyPos.y();
            double err = std::hypot(ex, ey);

            if (ballWrestling) {
                wanted = wrestleSide > 0 ? -2.96f : -.18f;
            } else if (hunt != Hunt::none || (chasing && err > 6.0)) {
                wanted = float(std::atan2(-dy / .62, dx));
            } else if (buddyPlay && yarnOn && dist > 1.0) {
                wanted = float(std::atan2(-dy / .62, dx));
            } else {
                wanted = cos(wanted) <= 0 ? -2.35f : -.8f;
            }
            float turn = wrapAngle(wanted - a.heading);
            if (abs(turn) > 2.2f && sin(wanted) < .4f && sin(a.heading + turn / 2) > .1f)
                turn -= turn > 0 ? 2 * PI : -2 * PI;
            float turnRate = ballWrestling ? 9.5f : (hunt != Hunt::none ? 15.0f : 11.0f);
            float stepAng = clamp(turn * float(1 - std::exp(-turnRate * dt)), -turnRate * float(dt),
                                  turnRate * float(dt));
            a.heading = wrapAngle(a.heading + stepAng);
            a.turnRate += (stepAng / float(dt) - a.turnRate) * float(1 - std::exp(-18 * dt));

            if (hunt == Hunt::stalk) {
                double creepSpeed = 12.0;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                StalkProp &sp = m.stalkProp[1];
                bool coverHide = isBallStalk && sp.active &&
                                 (sp.kind == 1 || sp.kind == 2 || sp.kind == 3 || sp.kind == 6);
                double wiggleStart = std::max(.4, stalkDuration - 1.35);
                if (isBallStalk) {
                    if (coverHide && huntT < wiggleStart * .55) {
                        double perpX = -uy, perpY = ux;
                        double peek = sin(huntT * 1.9) * 8.0 * bk;
                        QPointF hidePt = clampSpot(sp.pos + QPointF(-ux * 14.0 * bk + perpX * peek,
                                                                    -10.0 * bk + perpY * peek));
                        m.buddyVel = (hidePt - m.buddyPos) * 4.0;
                        m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                        stalkStepPhase += float(dt) * .6f;
                        stalkCreepEnv += (.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                        sp.wiggle = .25 * sin(huntT * 2.5);
                    } else if (huntT < wiggleStart) {
                        double cycle = std::fmod(huntT, 2.2);
                        double creepGate =
                            cycle < .90
                                ? smooth(float(cycle / .12)) * (1.0 - smooth(float((cycle - .78) / .12)))
                                : 0.0;
                        creepSpeed = 38.0 * creepGate;
                        stalkStepPhase += float(dt) * float(creepGate * 4.8);
                        stalkCreepEnv += (float(creepGate) - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                        QPointF desiredVel(ux * creepSpeed, uy * creepSpeed);
                        m.buddyVel += (desiredVel - m.buddyVel) * (1 - std::exp(-12.0 * dt));
                        m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                        if (sp.active)
                            sp.wiggle = sp.kind == 5 ? std::clamp(huntT / std::max(.5, stalkDuration), 0.0, 1.0)
                                                     : (.18 * creepGate * sin(huntT * 8.0));
                    } else {
                        creepSpeed = 0.0;
                        stalkCreepEnv += (0.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                        QPointF desiredVel(0, 0);
                        m.buddyVel += (desiredVel - m.buddyVel) * (1 - std::exp(-12.0 * dt));
                        m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                        float wr = smooth(float((huntT - wiggleStart) / .35));
                        if (sp.active)
                            sp.wiggle = sp.kind == 5 ? (0.85 + 0.15 * wr) : (wr * sin(huntT * 18.0));
                    }
                    if (sp.active && sp.kind == 4) {
                        sp.pos = m.buddyPos + QPointF(0, 6.0 * bk);
                        sp.creepLift = stalkCreepEnv;
                    } else if (sp.active && sp.kind == 5) {
                        sp.aimFrom = m.buddyPos + QPointF(ux * 14.0 * bk, -18.0 * bk);
                        sp.aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                        sp.pos = sp.aimTo;
                    }
                } else {
                    double creepFrac = huntT / std::max(.05, stalkDuration);
                    creepSpeed = creepFrac < .32 ? 52.0 : 12.0;
                    QPointF desiredVel(ux * creepSpeed, uy * creepSpeed);
                    m.buddyVel += (desiredVel - m.buddyVel) * (1 - std::exp(-12.0 * dt));
                    m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                }
                smoothSpeed += (std::hypot(m.buddyVel.x(), m.buddyVel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = 0;
            } else if (ballWrestling) {
                m.buddyPos = clampSpot(m.buddyPos + (wrestleCatPos - m.buddyPos) * (1 - std::exp(-10.0 * dt)));
                m.buddyVel = {};
                smoothSpeed = 0;
                a.push = 0;
            } else if (chasing || err > 6.0 || smoothSpeed > 8.0) {
                bool rushing = hunt == Hunt::pounce || rushTimer > 0;
                bool roamingNow = buddyPlay && yarnOn && ballAct == BallAct::roam;
                double omega = rushing ? 12.0 : (deskMode ? 6.8 : (roamingNow ? 4.2 : (directSpot ? 4.8 : 6.8)));
                double vmax = rushing ? 1800.0
                                      : (deskMode ? 900.0 : (roamingNow ? 190.0 : (directSpot ? 240.0 : 980.0)));
                double amax = rushing ? 15500.0 : (roamingNow ? 1000.0 : (directSpot ? 1400.0 : 4500.0));
                double ax = omega * omega * ex - 2.0 * omega * m.buddyVel.x();
                double ay = omega * omega * ey - 2.0 * omega * m.buddyVel.y();
                double am = std::hypot(ax, ay);
                if (am > amax) {
                    ax *= amax / am;
                    ay *= amax / am;
                }
                m.buddyVel.rx() += ax * dt;
                m.buddyVel.ry() += ay * dt;
                double spd = std::hypot(m.buddyVel.x(), m.buddyVel.y());
                if (spd > vmax) {
                    m.buddyVel *= vmax / spd;
                    spd = vmax;
                }
                m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                if (err < 2.5 && spd < 12.0) {
                    m.buddyVel = {};
                    spd = 0;
                }
                double accel = (spd - smoothSpeed) / dt;
                smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
                if (rushing && m.stalkProp[1].active && m.stalkProp[1].kind == 5) {
                    double ux = dx / std::max(dist, 1e-4);
                    m.stalkProp[1].aimFrom = m.buddyPos + QPointF(ux * 14.0 * bk, -18.0 * bk);
                    m.stalkProp[1].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                    m.stalkProp[1].pos = m.stalkProp[1].aimTo;
                    m.stalkProp[1].wiggle = 1.0;
                }
            } else {
                m.buddyVel *= std::exp(-16 * dt);
                if (std::hypot(m.buddyVel.x(), m.buddyVel.y()) < 4.0)
                    m.buddyVel = {};
                smoothSpeed += (std::hypot(m.buddyVel.x(), m.buddyVel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = clamp(float(-smoothSpeed / 600.0), -1.0f, 0.0f);
            }

            // Gentle cat-to-cat separation so the two cats never overlap into one blob
            if (m.catReady && !ballWrestling) {
                QPointF sep = m.buddyPos - m.catPos;
                double sd = std::hypot(sep.x(), sep.y());
                double minSep = 58.0 * k;
                if (sd > .5 && sd < minSep) {
                    m.buddyPos = clampSpot(m.buddyPos + sep / sd * ((minSep - sd) * .28));
                }
            }
        }

        double unit = smoothSpeed / bk;
        bool moving = !m.buddyAtDesk && (unit > 24.0 || (chasing && !ballWrestling));

        batCooldown = std::max(0.0, batCooldown - dt);
        bool pondDab = false;
        if (buddyPlay && yarnOn && ballAct == BallAct::pond && m.pond.active &&
            std::hypot(pondPerch.x() - m.buddyPos.x(), pondPerch.y() - m.buddyPos.y()) < 18.0 &&
            smoothSpeed < 22.0) {
            int nearIdx = 0;
            double bestD = 1e9;
            for (int fi = 0; fi < int(m.pond.fish.size()); ++fi) {
                QPointF fp = m.pond.pos + QPointF(m.pond.fish[fi].x, m.pond.fish[fi].y) * m.pond.scale;
                double d = std::hypot(fp.x() - m.buddyPos.x(), fp.y() - m.buddyPos.y());
                if (d < bestD) {
                    bestD = d;
                    nearIdx = fi;
                }
            }
            const auto &fish = m.pond.fish[nearIdx];
            QPointF fp = m.pond.pos + QPointF(fish.x, fish.y) * m.pond.scale;
            wanted = float(std::atan2(-(fp.y() - m.buddyPos.y()) / .62, fp.x() - m.buddyPos.x()));
            pondDabCooldown -= dt;
            if (pondDabCooldown <= 0 && (bestD < 85.0 * bk || pondDabCooldown <= -.8)) {
                pondDab = true;
                pawRight = !pawRight;
                m.pond.addRipple(fish.x, fish.y, t, 36.0, true);
                out.pondSplash = true;
                pondDabCooldown = randomRange(1.3, 2.3);
            }
        }
        if (buddyPlay && yarnOn && !curBallGrabbed && !watchingMain && ballAct == BallAct::chase &&
            hunt != Hunt::stalk && dist < targetGap + 20.0 && curBallZ < 32.0 &&
            (batCooldown <= 0 || fromRush)) {
            double r = randomRange(0.0, 1.0);
            bool hitFromRush = fromRush;
            fromRush = false;
            rushTimer = 0;
            Player::dismissStalkProp(m.stalkProp[1], t);
            if ((hitFromRush && curBallZ < 28.0 && ballSpd < 300.0 && r < .45) ||
                (!hitFromRush && ballSpd < 220.0 && r < .22)) {
                ballAct = BallAct::wrestle;
                ballActT = 0;
                ballActDur = randomRange(1.4, 2.1);
                ballBatsInRow = 0;
                chaseTimer = 0;
                kickEnv = 0;
                kickPhase = 0;
                pauseLook = 0;
                biteChomp = 0;
                wrestleSide = cos(a.heading) <= 0 ? 1.0f : -1.0f;
                float bh = wrestleSide > 0 ? -2.96f : -.18f;
                Pose sample = Player::makeBellyPose(a.pose, wrestleSide, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
                QPointF pocketOff = Player::rigPointToScreen(V3(5.0f, 0.0f, 4.0f), sample, bh, QPointF(), bk);
                wrestleCatPos = clampSpot(curBall - pocketOff);
                ballWrestling = true;
                chasing = false;
                hunt = Hunt::none;
            } else {
                swattedYarn = true;
                pawRight = !pawRight;
                // Occasionally pass/bat the ball toward Cat #1!
                QPointF targetPt = (m.catReady && randomRange(0, 1) < .35) ? m.catPos : (curBall + (curBall - m.buddyPos));
                double bx = targetPt.x() - curBall.x();
                double by = targetPt.y() - curBall.y();
                if (std::hypot(bx, by) < 12.0) {
                    bx = curBall.x() - m.buddyPos.x();
                    by = curBall.y() - m.buddyPos.y();
                }
                double bl = std::max(1.0, std::hypot(bx, by));
                out.batYarn = true;
                out.batBallIdx = targetBallIdx;
                out.batDir = QPointF(bx / bl, by / bl);
                if (!hitFromRush && r < .70) {
                    out.batStyle = 1;
                    batCooldown = randomRange(.55, .95);
                } else {
                    out.batStyle = 2;
                    batCooldown = randomRange(1.0, 1.8);
                }
                ballBatsInRow++;
                if (ballBatsInRow >= chaseBurstLimit)
                    enterRoam(5.0, 9.0);
            }
        }

        float runThreshold = a.act == Act::run ? 175.0f : 235.0f;
        if (swattedYarn || pondDab) {
            a.play(pawRight ? Act::rightPaw : Act::leftPaw, true);
        } else if (Player::hasDuration(a.act) && !Player::isFinished(a)) {
            // Let paw swat finish naturally
        } else if (hunt == Hunt::stalk) {
            a.play(Act::idle);
        } else if (hunt == Hunt::pounce || rushTimer > 0) {
            a.play(Act::run);
        } else if (ballWrestling) {
            a.play(Act::idle);
        } else if (moving) {
            a.play(unit > runThreshold ? Act::run : Act::walk);
        } else if (m.buddyAtDesk || (buddyPlay && yarnOn &&
                                     (ballAct == BallAct::roam || ballAct == BallAct::pond) &&
                                     smoothSpeed < 16.0)) {
            a.play(Act::sit);
        } else {
            a.play(Act::idle);
        }

        a.gait = a.act == Act::run ? clamp(float(unit / 120.0), 1.9f, 3.6f)
                                   : clamp(float(unit / 55.0), 1.1f, 2.6f);
        a.step(float(dt));
        m.buddyHeading = a.heading;

        stalkWeight += ((hunt == Hunt::stalk ? 1.0f : 0.0f) - stalkWeight) *
                       float(1 - std::exp(-(hunt == Hunt::stalk ? 16.0 : 14.0) * dt));
        pounceWeight += ((hunt == Hunt::pounce ? 1.0f : 0.0f) - pounceWeight) *
                        float(1 - std::exp(-(hunt == Hunt::pounce ? 20.0 : 12.0) * dt));
        typeWeight += ((deskActiveTyping ? 1.0f : 0.0f) - typeWeight) *
                      float(1 - std::exp(-(deskActiveTyping ? 18.0 : 11.0) * dt));
        typePulse = m.typedAt >= 0 ? float(std::exp(-std::max(0.0, t - m.typedAt) * 16.0)) : 0.0f;
        wrestleWeight += ((ballWrestling ? 1.0f : 0.0f) - wrestleWeight) *
                         float(1 - std::exp(-(ballWrestling ? 7.5 : 8.5) * dt));

        if (ballWrestling) {
            Pose bp = Player::makeBellyPose(a.pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            out.holdBall = true;
            out.holdBallIdx = targetBallIdx;
            out.ballWrestling = true;
            out.holdBallPos = Player::rigPointToScreen(V3(5.0f, 0.0f, 4.0f), bp, a.heading, m.buddyPos, bk);
        }

        out.stalking = hunt == Hunt::stalk;
        out.pouncing = hunt == Hunt::pounce;
        out.roaming = buddyPlay && yarnOn && ballAct == BallAct::roam;
        out.atPond = buddyPlay && yarnOn && ballAct == BallAct::pond;
        bool questionActive = m.questionAt >= 0 && t - m.questionAt < 1.5;
        bool exclaimActive = m.exclaimAt >= 0 && t - m.exclaimAt < 1.1;
        bool bannerActive = m.buddyBannerAt >= 0 && t - m.buddyBannerAt < 1.6;
        bool resizeActive = m.buddyResizeAt >= 0 && t - m.buddyResizeAt < 1.2;
        out.active = buddyPlay || moving || deskActiveTyping || spectating || hunt != Hunt::none || rushTimer > 0 ||
                     ballWrestling || wrestleWeight > .02f || typeWeight > .02f || m.draggingDesk ||
                     resizeActive || m.stalkProp[1].active || questionActive || exclaimActive || bannerActive ||
                     std::hypot(m.buddyVel.x(), m.buddyVel.y()) > 2.0;
        return out;
    }

    RigFrame buildLive(const Style &style) {
        Pose pose = a.pose;
        if (stalkWeight > .01f) {
            float ht = float(huntT);
            float wiggleRamp = 0.0f, wiggle = 0.0f, stride = 0.0f, tailSwish = 0.0f;
            float hindStride = 0.0f;
            if (isBallStalk) {
                float wiggleStart = max(.35f, float(stalkDuration) - 1.35f);
                wiggleRamp = smooth((ht - wiggleStart) / .35f);
                wiggle = sin(ht * 20.0f) * wiggleRamp;
                stride = sin(stalkStepPhase) * stalkCreepEnv * (1.0f - wiggleRamp);
                hindStride = stride * 5.0f;
                tailSwish = .20f * sin(ht * 2.6f) + .35f * sin(ht * 8.0f) * wiggleRamp;
            } else {
                float creepEnd = float(stalkDuration) * .32f;
                wiggleRamp = smooth((ht - creepEnd * .85f) / max(.05f, float(stalkDuration) * .18f));
                wiggle = sin(ht * 21.0f) * wiggleRamp;
                stride = sin(ht * 7.5f) * (1.0f - wiggleRamp);
                tailSwish = .35f * sin(ht * 8.0f);
            }
            Pose sp = pose;
            sp.hip = V3(-19.5f, wiggle * 5.6f, 21.5f + 2.6f * wiggleRamp);
            sp.chest = V3(15.5f, -wiggle * 1.1f, 18.5f);
            sp.head = V3(29.5f, -wiggle * .6f, 29.5f);
            sp.fl = V3(16.0f + stride * 7.0f, 8.0f, 5.0f + max(0.0f, stride) * 2.5f);
            sp.fr = V3(16.0f - stride * 7.0f, -8.0f, 5.0f + max(0.0f, -stride) * 2.5f);
            sp.hl = V3(-15.0f - hindStride, 9.2f + wiggle * 1.3f, 5.0f + max(0.0f, -stride) * 2.0f);
            sp.hr = V3(-15.0f + hindStride, -9.2f + wiggle * 1.3f, 5.0f + max(0.0f, stride) * 2.0f);
            sp.tailBase = V3(-13.0f, 0.0f, -2.0f);
            sp.headYaw = 0.0f;
            sp.headPitch = .04f;
            sp.headRoll = wiggle * .07f;
            sp.earBack = .68f;
            sp.eyeOpen = .56f;
            sp.tailUp = -.04f + .12f * sin(ht * 12.0f);
            sp.tailCurl = .06f;
            sp.tailSide = wiggle * .85f + tailSwish;
            sp.tailSideCurl = .22f * sin(ht * 8.0f - 1.0f);
            sp.tailWave = .24f;
            sp.squash = -.10f - .04f * abs(wiggle);
            pose = Player::mixPose(pose, sp, stalkWeight);
        }
        if (pounceWeight > .01f) {
            float p = clamp01(float(huntT / .24));
            float arc = sin(PI * p);
            Pose pp = pose;
            pp.hip = V3(-20.0f, 0.0f, 27.0f + arc * 6.0f);
            pp.chest = V3(15.0f, 0.0f, 31.0f + arc * 7.0f);
            pp.head = V3(30.0f, 0.0f, 45.0f + arc * 4.0f);
            pp.fl = V3(30.0f, 6.2f, 12.0f);
            pp.fr = V3(30.0f, -6.2f, 12.0f);
            pp.hl = V3(-28.0f, 7.2f, 10.0f);
            pp.hr = V3(-28.0f, -7.2f, 10.0f);
            pp.lift = arc * 20.0f;
            pp.squash = arc * .16f;
            pp.earBack = .85f;
            pp.eyeOpen = .82f;
            pp.tailUp = .28f;
            pp.tailCurl = .02f;
            pose = Player::mixPose(pose, pp, pounceWeight);
        }
        if (typeWeight > .01f) {
            Pose tp = pose;
            float hit = typePulse;
            bool tapRight = typeBeat;
            tp.hip = V3(-8.0f, 0.0f, 17.5f);
            tp.chest = V3(5.0f, 0.0f, 34.5f - hit * 1.4f);
            tp.head = V3(12.0f, 0.0f, 55.0f - hit * 1.8f);
            tp.headPitch = .06f - hit * .05f;
            tp.headRoll = (tapRight ? -.08f : .08f) * hit;
            tp.headYaw = (tapRight ? -.10f : .10f);
            tp.eyeOpen = max(pose.eyeOpen, .92f);
            tp.fl = tapRight ? V3(18.0f, 7.2f, 15.0f) : V3(23.0f, 6.2f, 5.5f + (1.0f - hit) * 4.5f);
            tp.fr = tapRight ? V3(23.0f, -6.2f, 5.5f + (1.0f - hit) * 4.5f) : V3(18.0f, -7.2f, 15.0f);
            tp.hl = V3(4.0f, 11.0f, 5.0f);
            tp.hr = V3(4.0f, -11.0f, 5.0f);
            tp.tailBase = V3(-13.0f, 0.0f, -9.0f);
            tp.tailUp = -.05f;
            tp.tailCurl = .10f;
            tp.tailSide = .75f + .18f * sin(float(nowT) * 3.5f);
            tp.tailSideCurl = .24f;
            tp.squash = -.04f * hit;
            pose = Player::mixPose(pose, tp, typeWeight);
        }
        if (abs(spectateYaw) > .01f || abs(spectateRoll) > .01f) {
            pose.headYaw += spectateYaw;
            pose.headRoll += spectateRoll;
            pose.earBack = clamp(pose.earBack - .12f, -.15f, 1.0f);
        }
        if (hunt == Hunt::none && !ballWrestling) {
            double qt = nowT - questionAt;
            if (questionAt >= 0 && qt < 1.5) {
                float w = smooth(float(qt / .12)) * (1.0f - smooth(float((qt - 1.15) / .35)));
                float dir = questionSide ? 1.0f : -1.0f;
                pose.headRoll += dir * .28f * w;
                pose.earBack = clamp(pose.earBack - .10f * w, -.15f, 1.0f);
            }
            double et = nowT - exclaimAt;
            if (exclaimAt >= 0 && et < .8) {
                float hp = clamp01(float(et / .28));
                float arc = sin(PI * hp);
                pose.head.z += 3.5f * arc;
                pose.earBack = clamp(pose.earBack - .18f * arc, -.15f, 1.0f);
            }
        }
        if (wrestleWeight > .01f) {
            Pose bp = Player::makeBellyPose(pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            pose = Player::mixPose(pose, bp, wrestleWeight);
        }
        return Rig::Build(pose, style, a.heading, a.eyes(), -1, a.time);
    }
};
thread_local BuddyPlayer liveBuddy;
} // namespace cat

CatStep stepCat(Motion &m, const QVariantMap &style, double seconds, QSize viewport) {
    return cat::livePlayer.step(m, style, seconds, viewport);
}

BuddyStep stepBuddy(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                    int mainWrestleBallIdx) {
    return cat::liveBuddy.step(m, style, seconds, viewport, mainWrestleBallIdx);
}

void resetCatTiming() {
    cat::livePlayer.previous = -1;
    cat::livePlayer.smoothSpeed = 0;
    cat::livePlayer.chasing = false;
    cat::livePlayer.dragging = false;
    cat::livePlayer.hasWander = false;
    cat::livePlayer.batCooldown = 0;
    cat::livePlayer.hunt = cat::Player::Hunt::none;
    cat::livePlayer.huntT = 0;
    cat::livePlayer.huntCooldown = 0;
    cat::livePlayer.lastDist = 0;
    cat::livePlayer.stalkWeight = 0;
    cat::livePlayer.pounceWeight = 0;
    cat::livePlayer.headPetWeight = 0;
    cat::livePlayer.bellyWeight = 0;
    cat::livePlayer.ballWrestleWeight = 0;
    cat::livePlayer.ballAct = cat::Player::BallAct::chase;
    cat::livePlayer.ballActT = 0;
    cat::livePlayer.ballActDur = 0;
    cat::livePlayer.ballBatsInRow = 0;
    cat::livePlayer.targetBallIdx = 0;
    cat::livePlayer.chaseBurstLimit = 2;
    cat::livePlayer.lastPropKind = 0;
    cat::livePlayer.chaseTimer = 0;
    cat::livePlayer.rushTimer = 0;
    cat::livePlayer.pondDabCooldown = 0;
    cat::livePlayer.seenThrowAt[0] = -10;
    cat::livePlayer.seenThrowAt[1] = -10;
    cat::livePlayer.isBallStalk = false;
    cat::livePlayer.fromRush = false;
    cat::livePlayer.stalkStepPhase = 0;
    cat::livePlayer.stalkCreepEnv = 0;
    cat::livePlayer.roamTarget = {};
    cat::livePlayer.pondPerch = {};
    cat::livePlayer.ballWrestleSide = 1.0f;
    cat::livePlayer.ballWrestleCatPos = {};
    cat::livePlayer.headPetting = false;
    cat::livePlayer.bellyPlaying = false;
    cat::livePlayer.bellyCharge = 0;
    cat::livePlayer.bellyCooldown = 0;
    cat::livePlayer.bellyPhase = cat::Player::BellyPhase::grapple;
    cat::livePlayer.phaseT = 0;
    cat::livePlayer.phaseDur = .42;
    cat::livePlayer.kickEnv = 0;
    cat::livePlayer.kickPhase = 0;
    cat::livePlayer.pauseLook = 0;
    cat::livePlayer.biteChomp = 0;
    cat::livePlayer.nextPauseToBite = true;
    cat::livePlayer.bellySide = 1.0f;
    cat::livePlayer.bellyTargetCatPos = {};
    cat::livePlayer.hugOffset = {};
    cat::livePlayer.escapePull = {};
    cat::livePlayer.biteAt = -10;
    cat::livePlayer.petLocalLeft = 0;
    cat::livePlayer.petLocalY = 0;
    cat::livePlayer.typeWeight = 0;
    cat::livePlayer.typePulse = 0;
    cat::livePlayer.typedAt = -10;
    cat::livePlayer.questionAt = -10;
    cat::livePlayer.exclaimAt = -10;
    cat::livePlayer.hasMousePos = false;
    cat::livePlayer.cursorSpeed = 0;
    cat::liveBuddy.reset();
}

/** @brief Render with the original camera, bone blending, eye highlights and shadows. */
void renderRig(QPainter &p, const QVariantMap &s, const Motion &m, double t) {
    thread_local cat::Renderer renderer;
    cat::Style style(s);
    cat::RigFrame frame;
    if (m.ready) {
        frame = cat::livePlayer.buildLive(style);
    } else {
        cat::Player still;
        frame = still.buildStill(style, m, t);
    }
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
}

/** @brief Render the second desk cat with its contrasting coat and 3D-projected round glasses. */
void renderBuddy(QPainter &p, const QVariantMap &s, const Motion &m, double) {
    thread_local cat::Renderer renderer;
    cat::Style style = cat::makeBuddyStyle(s);
    cat::RigFrame frame = cat::liveBuddy.buildLive(style);
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
    cat::drawGlasses(p, frame, m.buddyAtDesk ? cat::liveBuddy.typeWeight : 0.0f);
}
