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

/** @brief Share one offscreen EGL/GL renderer per thread across all cats. */
static Renderer &sharedRenderer() {
    thread_local Renderer renderer;
    return renderer;
}

/** @brief Autonomous cat brain ported from upstream Follower.cs with spring pursuit & idle life. */
struct Player {
    enum class Hunt { none, stalk, bound, pounce };
    Animator a{};
    double previous = -1;
    double lastDizzy = -2, lastHappy = -2, lastVoice = -2, lastRoll = -2;
    double nextStretch = 12, nextWander = 8, wanderUntil = -1, batCooldown = 0;
    double smoothSpeed = 0;
    Hunt hunt = Hunt::none;
    double huntT = 0, stalkDuration = .56, pounceDuration = .24, huntCooldown = 0, lastDist = 0, cursorSpeed = 0;
    float stalkWeight = 0, boundWeight = 0, pounceWeight = 0, movieWeight = 0;
    float boundPhase = 0;
    float typeWeight = 0, typePulse = 0;
    enum class BellyPhase { grapple, kickBurst, pause, bite };
    enum class BallAct { roam, chase, wrestle, pond };
    enum class PondStage { approach, climb, perch, dismount };
    float headPetWeight = 0, bellyWeight = 0, ballWrestleWeight = 0, playFightWeight = 0;
    double headPetHold = 0, bellyCharge = 0, bellyT = 0, bellyCooldown = 0;
    double nextBite = 1.4, biteAt = -10, purrSoundCooldown = 0;
    double earFlickAt = -10, earScratchAt = -10, earScratchDur = .95, subtleCooldown = 0;
    float earScratchSide = 1.0f, subtleGlanceYaw = 0.0f;
    float fallLookPitch = 0.0f;
    double fallStartleAt = -10, seenFallLandAt = -10;
    BellyPhase bellyPhase = BellyPhase::grapple;
    BallAct ballAct = BallAct::chase;
    PondStage pondStage = PondStage::approach;
    int targetPondIdx = 0;
    int targetPondSlot = 0;
    double pondStageT = 0, lastPondScale = 1.0, pondRestCooldown = 0;
    float pawShakePhase = 0.0f;
    bool pawShaking = false;
    QPointF pondApproachPos{}, climbFrom{}, climbTo{};
    double ballActT = 0, ballActDur = 0;
    int ballBatsInRow = 0;
    int targetBallIdx = 0;
    int chaseBurstLimit = 2;
    int lastPropKind = 0;
    double chaseTimer = 0, rushTimer = 0, pondDabCooldown = 0;
    double ballSessionTimer = 0, ballSessionDur = 30.0;
    float pondWeight = 0, pondLookYaw = 0, dipPhase = 0;
    int dipBurstLeft = 0;
    bool dipRight = false, dipSplashFired = false, hasLastPond = false;
    double seenThrowAt[2] = {-10, -10};
    bool isBallStalk = false, fromRush = false;
    bool stalkUseCover = false;
    QPointF stalkCoverSpot{};
    float stalkStepPhase = 0, stalkCreepEnv = 0;
    QPointF roamTarget{}, pondPerch{}, lastPondPos{};
    float ballWrestleSide = 1.0f;
    QPointF ballWrestleCatPos{};

    static bool isInsidePond(const Motion &m, const QVariantMap &s, QPointF pt, double scale, double pad = 14.0) {
        if (!s.value("pondEnabled", true).toBool())
            return false;
        for (int i = 0; i < Motion::kMaxPonds; ++i) {
            const KoiPond &pd = m.pondAt(i);
            if (!pd.active)
                continue;
            double ex = pd.rx * pd.scale * 1.44 + pad * scale;
            double ey = pd.ry * pd.scale * 1.48 + pad * scale;
            double nx = (pt.x() - pd.pos.x()) / std::max(1.0, ex);
            double ny = (pt.y() - pd.pos.y()) / std::max(1.0, ey);
            if (nx * nx + ny * ny < 1.0)
                return true;
        }
        return false;
    }

    static bool isInsidePondWater(const Motion &m, const QVariantMap &s, QPointF pt) {
        if (!s.value("pondEnabled", true).toBool())
            return false;
        for (int i = 0; i < Motion::kMaxPonds; ++i) {
            const KoiPond &pd = m.pondAt(i);
            if (!pd.active)
                continue;
            double ex = pd.rx * pd.scale * 1.02;
            double ey = pd.ry * pd.scale * 0.71;
            double nx = (pt.x() - pd.pos.x()) / std::max(1.0, ex);
            double ny = (pt.y() - pd.pos.y()) / std::max(1.0, ey);
            if (nx * nx + ny * ny < 1.0)
                return true;
        }
        return false;
    }

    static QPointF avoidPonds(const Motion &m, const QVariantMap &s, QPointF pt, double scale,
                              double viewW, double viewH) {
        if (!s.value("pondEnabled", true).toBool())
            return pt;
        double padX = std::min(viewW * .5, std::max(28.0, 44.0 * scale));
        double minY = std::min(viewH * .5, std::max(34.0, 64.0 * scale));
        double maxY = std::max(minY, viewH - std::max(20.0, 28.0 * scale));
        auto clampPt = [&](QPointF q) {
            return QPointF(std::clamp(q.x(), padX, std::max(padX, viewW - padX)),
                           std::clamp(q.y(), minY, maxY));
        };
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < Motion::kMaxPonds; ++i) {
                const KoiPond &pd = m.pondAt(i);
                if (!pd.active)
                    continue;
                double ex = pd.rx * pd.scale * 1.44 + 14.0 * scale;
                double ey = pd.ry * pd.scale * 1.48 + 14.0 * scale;
                double nx = (pt.x() - pd.pos.x()) / std::max(1.0, ex);
                double ny = (pt.y() - pd.pos.y()) / std::max(1.0, ey);
                double r2 = nx * nx + ny * ny;
                if (r2 < 1.0) {
                    double ux = r2 < 1e-4 ? 0.0 : (nx / std::sqrt(r2));
                    double uy = r2 < 1e-4 ? -1.0 : (ny / std::sqrt(r2));
                    QPointF cand = clampPt(QPointF(pd.pos.x() + ux * ex * 1.03,
                                                   pd.pos.y() + uy * ey * 1.03));
                    double cx = (cand.x() - pd.pos.x()) / std::max(1.0, ex);
                    double cy = (cand.y() - pd.pos.y()) / std::max(1.0, ey);
                    if (cx * cx + cy * cy < .99) {
                        double ix = viewW * .5 - pd.pos.x();
                        double iy = viewH * .5 - pd.pos.y();
                        double il = std::max(1.0, std::hypot(ix, iy));
                        cand = clampPt(QPointF(pd.pos.x() + (ix / il) * ex * 1.05,
                                               pd.pos.y() + (iy / il) * ey * 1.05));
                    }
                    pt = cand;
                }
            }
        }
        return pt;
    }

    static QPointF steerAroundPonds(const Motion &m, const QVariantMap &s, QPointF from, QPointF to, double scale,
                                    double viewW, double viewH) {
        if (!s.value("pondEnabled", true).toBool())
            return to;
        double segX = to.x() - from.x();
        double segY = to.y() - from.y();
        if (std::hypot(segX, segY) < 18.0)
            return to;
        double padX = std::min(viewW * .5, std::max(28.0, 44.0 * scale));
        double minY = std::min(viewH * .5, std::max(34.0, 64.0 * scale));
        double maxY = std::max(minY, viewH - std::max(20.0, 28.0 * scale));
        auto clampPt = [&](QPointF q) {
            return QPointF(std::clamp(q.x(), padX, std::max(padX, viewW - padX)),
                           std::clamp(q.y(), minY, maxY));
        };
        double bestBlockDist = 1e9;
        QPointF result = to;
        for (int i = 0; i < Motion::kMaxPonds; ++i) {
            const KoiPond &pd = m.pondAt(i);
            if (!pd.active)
                continue;
            double ex = pd.rx * pd.scale * 1.46 + 15.0 * scale;
            double ey = pd.ry * pd.scale * 1.50 + 15.0 * scale;
            double p0x = (from.x() - pd.pos.x()) / std::max(1.0, ex);
            double p0y = (from.y() - pd.pos.y()) / std::max(1.0, ey);
            double dx = segX / std::max(1.0, ex);
            double dy = segY / std::max(1.0, ey);
            double denom = dx * dx + dy * dy;
            if (denom < 1e-6)
                continue;
            double u = std::clamp(-(p0x * dx + p0y * dy) / denom, 0.0, 1.0);
            double cx = p0x + u * dx;
            double cy = p0y + u * dy;
            if (cx * cx + cy * cy >= .99)
                continue;
            double blockD = u * std::hypot(segX, segY);
            if (blockD >= bestBlockDist)
                continue;
            double angFrom = std::atan2(p0y, p0x);
            double bestCost = 1e9;
            QPointF bestWp = to;
            for (double side : {1.0, -1.0}) {
                double angWp = angFrom + side * 0.95;
                QPointF wp = clampPt(QPointF(pd.pos.x() + std::cos(angWp) * ex * 1.12,
                                             pd.pos.y() + std::sin(angWp) * ey * 1.12));
                if (isInsidePond(m, s, wp, scale, 8.0))
                    continue;
                double cost = std::hypot(wp.x() - from.x(), wp.y() - from.y()) +
                              std::hypot(to.x() - wp.x(), to.y() - wp.y());
                if (cost < bestCost) {
                    bestCost = cost;
                    bestWp = wp;
                }
            }
            if (bestCost < 1e8) {
                bestBlockDist = blockD;
                result = bestWp;
            }
        }
        return result;
    }

    static bool findRealCoverSpot(const Motion &m, const QVariantMap &s, QPointF catPos, QPointF ballPos,
                                  double scale, double viewW, double viewH, QPointF &outSpot, bool &outIsEdge) {
        outIsEdge = false;
        double bestDist = 300.0;
        bool found = false;
        double padX = std::min(viewW * .5, 54.0 * scale);
        double minY = std::min(viewH * .5, 72.0 * scale);
        double maxY = std::max(minY, viewH - 36.0 * scale);
        auto clampCover = [&](QPointF c) {
            return QPointF(std::clamp(c.x(), padX, std::max(padX, viewW - padX)),
                           std::clamp(c.y(), minY, maxY));
        };
        auto considerDesk = [&](QPointF center, double offsetR) {
            double dCat = std::hypot(catPos.x() - center.x(), catPos.y() - center.y());
            double dBall = std::hypot(center.x() - ballPos.x(), center.y() - ballPos.y());
            if (dCat >= 380.0 || dBall <= 130.0)
                return;
            double bx = center.x() - ballPos.x();
            double by = center.y() - ballPos.y();
            double bl = std::max(1.0, std::hypot(bx, by));
            QPointF cand = clampCover(QPointF(center.x() + (bx / bl) * offsetR, center.y() + (by / bl) * offsetR));
            if (isInsidePond(m, s, cand, scale, 12.0))
                return;
            double dCand = std::hypot(cand.x() - catPos.x(), cand.y() - catPos.y());
            if (dCand < bestDist) {
                bestDist = dCand;
                outSpot = cand;
                found = true;
            }
        };
        if (s.value("pondEnabled", true).toBool()) {
            static const double kAngOffsets[3] = {0.0, 1.13446, -1.13446}; // 0°, +65°, -65°
            for (int i = 0; i < Motion::kMaxPonds; ++i) {
                const KoiPond &pd = m.pondAt(i);
                if (!pd.active)
                    continue;
                double dCat = std::hypot(catPos.x() - pd.pos.x(), catPos.y() - pd.pos.y());
                double dBall = std::hypot(pd.pos.x() - ballPos.x(), pd.pos.y() - ballPos.y());
                if (dCat >= 380.0 || dBall <= 130.0)
                    continue;
                double ex = pd.rx * pd.scale * 1.54 + 20.0 * scale;
                double ey = pd.ry * pd.scale * 1.58 + 20.0 * scale;
                double baseAng = std::atan2(pd.pos.y() - ballPos.y(), pd.pos.x() - ballPos.x());
                for (double off : kAngOffsets) {
                    double ang = baseAng + off;
                    QPointF cand = clampCover(QPointF(pd.pos.x() + std::cos(ang) * ex,
                                                      pd.pos.y() + std::sin(ang) * ey));
                    if (isInsidePond(m, s, cand, scale, 12.0))
                        continue;
                    double dCand = std::hypot(cand.x() - catPos.x(), cand.y() - catPos.y());
                    if (dCand < bestDist) {
                        bestDist = dCand;
                        outSpot = cand;
                        found = true;
                        break;
                    }
                }
            }
        }
        if (m.buddyReady && s.value("buddy", true).toBool())
            considerDesk(m.buddyDesk, 76.0 * scale);
        if (found)
            return true;
        if (catPos.x() < 165.0 || catPos.x() > viewW - 165.0 || catPos.y() > viewH - 150.0) {
            outIsEdge = true;
            outSpot = catPos;
            return true;
        }
        return false;
    }

    static void beginStalk(StalkProp &sp, int &lastKind, bool &useCover, QPointF &coverSpot, const Motion &m,
                           const QVariantMap &s, QPointF catPos, QPointF ballPos, double scale, double t,
                           double viewW, double viewH, int forceKind = 0) {
        useCover = false;
        sp.active = false;
        sp.kind = 0;
        sp.vanishAt = -10;
        QPointF safeCat = avoidPonds(m, s, catPos, scale, viewW, viewH);
        int kind = 0;
        if (forceKind == 4 || forceKind == 5) {
            kind = forceKind;
        } else {
            QPointF foundSpot{};
            bool isEdge = false;
            bool hasCover = findRealCoverSpot(m, s, safeCat, ballPos, scale, viewW, viewH, foundSpot, isEdge);
            if (hasCover && !isEdge && randomRange(0, 1) < .65) {
                useCover = true;
                coverSpot = foundSpot;
                lastKind = 0;
                return;
            }
            if (!isEdge) {
                double r = randomRange(0, 1);
                if (r < .36)
                    kind = (lastKind == 4) ? 5 : 4;
                else if (r < .72)
                    kind = (lastKind == 5) ? 4 : 5;
                else
                    kind = 0;
            }
        }
        lastKind = kind;
        if (kind == 0)
            return;
        double dx = ballPos.x() - safeCat.x();
        double dy = ballPos.y() - safeCat.y();
        double d = std::max(1.0, std::hypot(dx, dy));
        double ux = dx / d;
        sp.kind = kind;
        sp.bornAt = t;
        sp.vanishAt = -10;
        sp.scale = scale;
        sp.wiggle = 0;
        sp.creepLift = 0;
        sp.facingRight = ux >= 0;
        sp.active = true;
        if (kind == 4) {
            sp.pos = safeCat + QPointF(0, 6.0 * scale);
        } else {
            sp.pos = ballPos;
            sp.aimFrom = safeCat + QPointF(ux * 14.0 * scale, -18.0 * scale);
            sp.aimTo = ballPos;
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
    static int pickActivePondIndex(const Motion &m) {
        int ids[Motion::kMaxPonds]{};
        int n = 0;
        for (int i = 0; i < Motion::kMaxPonds; ++i)
            if (m.pondAt(i).active)
                ids[n++] = i;
        if (n == 0)
            return -1;
        return ids[int(randomRange(0, double(n))) % n];
    }
    static constexpr double kPondSlotAngles[5] = {-2.38, 0.38, -1.57, 2.48, 1.12};
    static QPointF pickPondApproach(const KoiPond &pond, int slot, double scale = 1.0) {
        double ang = kPondSlotAngles[std::clamp(slot, 0, 4)];
        double ax = pond.rx * pond.scale * 1.54 + 22.0 * scale;
        double ay = pond.ry * pond.scale * 1.58 + 22.0 * scale;
        return pond.pos + QPointF(std::cos(ang) * ax, std::sin(ang) * ay);
    }
    static QPointF pickPondPerch(const KoiPond &pond, int slot, double) {
        double ang = kPondSlotAngles[std::clamp(slot, 0, 4)];
        double ryMul = std::sin(ang) > 0.15 ? 1.22 : 1.12;
        return pond.pos + QPointF(std::cos(ang) * pond.rx * pond.scale * 1.24,
                                  std::sin(ang) * pond.ry * pond.scale * ryMul);
    }
    static int claimPondSlot(Motion &m, int catId, int pondIdx, QPointF catPos = {}) {
        const KoiPond &pond = m.pondAt(pondIdx);
        auto slotEligible = [&](int slot, double minAngSep) {
            for (int other = 0; other < 3; ++other) {
                if (other == catId || m.pondCatPond[other] != pondIdx || m.pondCatSlot[other] < 0)
                    continue;
                if (m.pondCatSlot[other] == slot)
                    return false;
                double d = std::abs(wrapAngle(float(kPondSlotAngles[slot] -
                                                    kPondSlotAngles[std::clamp(m.pondCatSlot[other], 0, 4)])));
                if (d < minAngSep)
                    return false;
            }
            return true;
        };
        int bestSlot = std::clamp(catId, 0, 4);
        double bestDist = 1e9;
        for (double minSep : {0.75, 0.0}) {
            bool found = false;
            for (int slot = 0; slot < 5; ++slot) {
                if (!slotEligible(slot, minSep))
                    continue;
                QPointF ap = pickPondApproach(pond, slot, 1.0);
                double d = catPos.isNull() ? double(slot) : std::hypot(ap.x() - catPos.x(), ap.y() - catPos.y());
                if (d < bestDist) {
                    bestDist = d;
                    bestSlot = slot;
                    found = true;
                }
            }
            if (found)
                break;
        }
        m.pondCatPond[catId] = pondIdx;
        m.pondCatSlot[catId] = bestSlot;
        return bestSlot;
    }
    static void releasePondSlot(Motion &m, int catId) {
        if (catId >= 0 && catId < 3) {
            m.pondCatPond[catId] = -1;
            m.pondCatSlot[catId] = -1;
        }
    }
    static int findFriendPondIndex(const Motion &m, int myCatId) {
        for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
            if (!m.pondAt(pi).active)
                continue;
            int count = 0;
            bool hasFriend = false;
            for (int c = 0; c < 3; ++c) {
                if (m.pondCatPond[c] == pi) {
                    count++;
                    if (c != myCatId)
                        hasFriend = true;
                }
            }
            if (hasFriend && count < 4)
                return pi;
        }
        return -1;
    }
    // Ethology-grounded social play-fighting poses & coordinator (never aggressive flattened ears!).
    static Pose makeCrabWalkPose(const Pose &base, float phase, float side) {
        Pose cp = base;
        float hop = std::pow(std::max(0.0f, sin(phase)), 1.4f);
        cp.lift = 7.5f * hop;
        cp.squash = -.08f + .10f * hop;
        cp.hip = V3(-14.0f, 0.0f, 26.2f);
        cp.chest = V3(12.0f, 0.0f, 34.0f);
        cp.head = V3(22.0f, 0.0f, 44.0f);
        cp.headYaw = side * 0.65f;
        cp.headRoll = -side * 0.12f;
        cp.headPitch = .08f;
        cp.earBack = -.06f;
        cp.eyeOpen = 1.0f;
        cp.fl = V3(14.0f, 7.6f, 4.0f + 4.5f * hop);
        cp.fr = V3(14.0f, -7.6f, 4.0f + 4.5f * hop);
        cp.hl = V3(-14.0f, 8.2f, 4.0f + 3.8f * hop);
        cp.hr = V3(-14.0f, -8.2f, 4.0f + 3.8f * hop);
        cp.tailUp = .85f;
        cp.tailCurl = .58f;
        cp.tailSide = -side * .28f + .14f * sin(phase * 1.5f);
        return cp;
    }
    static Pose makeBoxSwatPose(const Pose &base, float phase, bool rightPaw, bool isDodging) {
        Pose bp = base;
        float reach = isDodging ? 0.0f : std::pow(std::max(0.0f, sin(phase * PI)), 0.75f);
        bp.hip = V3(-15.0f, 0.0f, 16.0f);
        bp.chest = V3(8.0f, 0.0f, 34.0f);
        bp.head = V3(16.0f, 0.0f, 47.0f);
        bp.earBack = -.14f;
        bp.eyeOpen = 1.0f;
        if (isDodging) {
            bp.headPitch = .18f;
            bp.headRoll = rightPaw ? .22f : -.22f;
            bp.head.x -= 4.0f;
            bp.fl = V3(12.0f, 9.0f, 19.0f);
            bp.fr = V3(12.0f, -9.0f, 19.0f);
        } else {
            bp.headPitch = -.06f;
            bp.headRoll = rightPaw ? -.10f : .10f;
            if (rightPaw) {
                bp.fr = V3(16.0f + 14.0f * reach, -5.0f + 4.5f * reach, 20.0f + 12.0f * reach);
                bp.fl = V3(14.0f, 8.2f, 17.0f);
            } else {
                bp.fl = V3(16.0f + 14.0f * reach, 5.0f - 4.5f * reach, 20.0f + 12.0f * reach);
                bp.fr = V3(14.0f, -8.2f, 17.0f);
            }
        }
        bp.hl = V3(-14.0f, 8.8f, 4.5f);
        bp.hr = V3(-14.0f, -8.8f, 4.5f);
        bp.tailUp = .58f;
        bp.tailSide = sin(phase * PI * 2.0f) * .35f;
        return bp;
    }
    static Pose makeTumbleTopPose(const Pose &base, float phase) {
        Pose tp = base;
        float bob = std::abs(sin(phase));
        tp.hip = V3(-16.0f, 0.0f, 22.0f + 2.0f * bob);
        tp.chest = V3(13.0f, 0.0f, 24.0f + 3.0f * bob);
        tp.head = V3(25.0f, 0.0f, 35.0f + 2.0f * bob);
        tp.headPitch = -.34f;
        tp.headRoll = .12f * sin(phase * 1.4f);
        tp.earBack = -.08f;
        tp.eyeOpen = 1.0f;
        float lBat = std::max(0.0f, sin(phase * 2.2f));
        float rBat = std::max(0.0f, sin(phase * 2.2f + PI));
        tp.fl = V3(20.0f + 7.0f * lBat, 7.2f, 7.5f + 8.5f * lBat);
        tp.fr = V3(20.0f + 7.0f * rBat, -7.2f, 7.5f + 8.5f * rBat);
        tp.hl = V3(-18.0f, 8.4f, 4.5f);
        tp.hr = V3(-18.0f, -8.4f, 4.5f);
        tp.tailUp = .72f;
        tp.tailSide = .42f * sin(phase * 2.0f);
        return tp;
    }
    static bool isCatInPlayFight(const PlayFight &pf, int catId) {
        return pf.active && (pf.catA == catId || pf.catB == catId);
    }
    static bool computePlayFightSteer(const Motion &m, int catId, double scale, double viewW, double viewH,
                                      const QVariantMap &s, QPointF &outGoal, double &outVmax, double &outOmega,
                                      bool &outLockFace, float &outFaceHeading) {
        const PlayFight &pf = m.playFight;
        if (!isCatInPlayFight(pf, catId))
            return false;
        bool isA = (catId == pf.catA);
        bool isTop = (catId == pf.topCat);
        double dir = isA ? -1.0 : 1.0;
        QPointF axis(std::cos(pf.arenaAngle), std::sin(pf.arenaAngle));
        QPointF perp(-axis.y(), axis.x());
        auto safePt = [&](QPointF p) {
            double padX = std::min(viewW * .5, std::max(34.0, 48.0 * scale));
            double minY = std::min(viewH * .5, std::max(44.0, 72.0 * scale));
            double maxY = std::max(minY, viewH - std::max(24.0, 32.0 * scale));
            QPointF c(std::clamp(p.x(), padX, std::max(padX, viewW - padX)),
                      std::clamp(p.y(), minY, maxY));
            return avoidPonds(m, s, c, scale, viewW, viewH);
        };
        auto posOf = [&](int id) -> QPointF {
            if (id == 0)
                return m.catPos;
            if (id == 1)
                return m.buddyPos;
            if (id == 2)
                return m.cat2Pos;
            int ei = id - 10;
            if (ei >= 0 && ei < Motion::kMaxExtraCats)
                return m.extraFloorCats[ei].pos;
            return pf.arenaCenter;
        };
        int otherId = isA ? pf.catB : pf.catA;
        QPointF myPos = posOf(catId);
        QPointF otherPos = posOf(otherId);
        float faceOther = float(std::atan2(-(otherPos.y() - myPos.y()) / .62, otherPos.x() - myPos.x()));

        outLockFace = true;
        outFaceHeading = faceOther;
        outVmax = 360.0;
        outOmega = 6.2;

        switch (pf.phase) {
        case PlayFight::Phase::lockOn: {
            outGoal = safePt(pf.arenaCenter + axis * (dir * (isTop ? 92.0 : 84.0) * scale));
            outVmax = isTop ? 130.0 : 90.0;
            outOmega = 4.6;
            break;
        }
        case PlayFight::Phase::crabHop: {
            if (!isTop) {
                double lat = sin(pf.phaseT * 4.2) * 34.0 * scale;
                outGoal = safePt(pf.arenaCenter + axis * (dir * 66.0 * scale) + perp * lat);
                outFaceHeading = wrapAngle(faceOther + (dir < 0 ? 1.4f : -1.4f));
                outVmax = 260.0;
                outOmega = 6.4;
            } else {
                outGoal = safePt(pf.arenaCenter + axis * (dir * 42.0 * scale));
                outVmax = 380.0;
                outOmega = 7.0;
            }
            break;
        }
        case PlayFight::Phase::boxSwat: {
            outGoal = safePt(pf.arenaCenter + axis * (dir * 33.0 * scale));
            outVmax = 280.0;
            outOmega = 6.8;
            break;
        }
        case PlayFight::Phase::tumble: {
            outGoal = safePt(pf.arenaCenter + axis * (dir * (isTop ? 24.0 : 28.0) * scale));
            outFaceHeading = isTop ? faceOther : (std::cos(faceOther) <= 0 ? -2.96f : -.18f);
            outVmax = 260.0;
            outOmega = 7.2;
            break;
        }
        case PlayFight::Phase::pause: {
            outGoal = safePt(pf.arenaCenter + axis * (dir * 48.0 * scale));
            outVmax = 220.0;
            outOmega = 5.8;
            break;
        }
        case PlayFight::Phase::chaseRev: {
            // Former bottom cat chases former top cat forward along the runner's own side (zero cross-through!).
            double prog = std::clamp(pf.phaseT / std::max(.2, pf.phaseDur), 0.0, 1.0);
            double chaseDir = (pf.topCat == pf.catA) ? -1.0 : 1.0;
            double arc = 220.0 * prog * chaseDir;
            double sw = sin(prog * PI * 1.4) * 52.0;
            double lead = (isTop ? 65.0 : -35.0) * chaseDir; // former top flees ahead, former bottom chases behind
            double latSep = (isTop ? -14.0 : 14.0) * scale;
            outGoal = safePt(pf.arenaCenter + axis * (arc + lead) + perp * (sw + latSep));
            outLockFace = false;
            outVmax = isTop ? 360.0 : 395.0;
            outOmega = 7.2;
            break;
        }
        default:
            return false;
        }
        return true;
    }
    static void applyPlayFightPose(const Motion &m, int catId, double nowT, Pose &pose, float fightWeight,
                                   EyeMode &eyeMode) {
        if (fightWeight <= .01f || !isCatInPlayFight(m.playFight, catId))
            return;
        const PlayFight &pf = m.playFight;
        bool isTop = (catId == pf.topCat);
        Pose fp = pose;
        switch (pf.phase) {
        case PlayFight::Phase::lockOn: {
            if (isTop) {
                fp.hip.z -= 7.0f;
                fp.chest.z -= 8.0f;
                fp.head.z -= 6.5f;
                fp.headPitch = -.10f;
                fp.earBack = -.10f;
                fp.tailUp = -.05f;
                fp.tailSide = .35f * sin(float(nowT) * 7.5f);
            } else {
                fp.earBack = -.16f;
                fp.headPitch = .08f;
                fp.tailUp = .52f;
                fp.tailSide = .28f * sin(float(nowT) * 5.2f);
            }
            break;
        }
        case PlayFight::Phase::crabHop: {
            if (!isTop) {
                float side = (catId == pf.catA) ? 1.0f : -1.0f;
                fp = makeCrabWalkPose(pose, float(pf.phaseT * 9.5), side);
            } else {
                fp = makeBoundPose(pose, frac(float(pf.phaseT * 3.1)));
            }
            break;
        }
        case PlayFight::Phase::boxSwat: {
            bool myTurn = ((pf.swatBeat % 2 == 0) == (catId == pf.catA));
            float sub = frac(float(pf.phaseT / 0.38));
            bool rightPaw = ((pf.swatBeat / 2) % 2 == 0);
            fp = makeBoxSwatPose(pose, sub, rightPaw, !myTurn);
            break;
        }
        case PlayFight::Phase::tumble: {
            if (isTop) {
                fp = makeTumbleTopPose(pose, float(pf.phaseT * 7.0));
            } else {
                float side = (catId == pf.catA) ? 1.0f : -1.0f;
                float kick = .78f + .22f * sin(float(pf.phaseT * 6.0));
                float chomp = std::max(0.0f, sin(float(pf.phaseT * 5.2) - .8f));
                fp = makeBellyPose(pose, side, float(pf.phaseT), kick, float(pf.phaseT * 18.0), chomp, .12f);
            }
            break;
        }
        case PlayFight::Phase::pause: {
            fp.earBack = -.18f;
            fp.headPitch = .06f;
            fp.headRoll = (catId == pf.catA ? .16f : -.16f);
            fp.tailUp = .58f;
            fp.tailSide = .30f * sin(float(nowT) * 6.0f);
            break;
        }
        case PlayFight::Phase::chaseRev:
        default:
            return;
        }
        pose = mixPose(pose, fp, fightWeight);
        eyeMode = EyeMode::open;
    }
    static void stepPlayFight(Motion &m, const QVariantMap &s, double t, double dt, QSize viewport,
                              bool mainEligible, bool mainBusy, bool &outSwat) {
        outSwat = false;
        PlayFight &pf = m.playFight;
        bool inMovie = s.value("movieMode").toBool() || m.fullscreenActive;
        bool compFree = s.value("companion", true).toBool() && s.value("companionFreeRoam", false).toBool() &&
                        m.cat2Ready;
        int bMode = s.value("buddyMode").toInt();
        if (bMode == 0 && s.value("buddyPlay").toBool())
            bMode = 2;
        bool buddyFree = s.value("buddy", true).toBool() && bMode == 2 && m.buddyReady && !m.buddyAtDesk;

        auto posOf = [&](int id) -> QPointF {
            if (id == 0)
                return m.catPos;
            if (id == 1)
                return m.buddyPos;
            if (id == 2)
                return m.cat2Pos;
            int ei = id - 10;
            if (ei >= 0 && ei < Motion::kMaxExtraCats)
                return m.extraFloorCats[ei].pos;
            return {};
        };
        auto isEligible = [&](int id) -> bool {
            if (inMovie)
                return false;
            if (id >= 0 && id < 3 && m.pondCatPond[id] >= 0)
                return false;
            if (id == 0)
                return mainEligible && !mainBusy && m.catReady;
            if (id == 1)
                return buddyFree;
            if (id == 2)
                return compFree;
            int ei = id - 10;
            return ei >= 0 && ei < Motion::kMaxExtraCats && m.extraFloorCats[ei].active &&
                   m.extraFloorCats[ei].freeRoam;
        };
        double viewW = std::max(240.0, double(viewport.width()));
        double viewH = std::max(240.0, double(viewport.height()));
        double k = std::clamp(s.value("size", 64.0).toDouble(), 24.0, 140.0) / 64.0;

        if (pf.active) {
            bool ballNear = false;
            if (s.value("yarn").toBool()) {
                for (int bi = 0; bi < m.activeBalls(); ++bi) {
                    if (m.ballThrownTime(bi) >= 0 && t - m.ballThrownTime(bi) < .35 &&
                        std::hypot(m.ballPos(bi).x() - pf.arenaCenter.x(),
                                   m.ballPos(bi).y() - pf.arenaCenter.y()) < 120.0)
                        ballNear = true;
                }
            }
            if (!isEligible(pf.catA) || !isEligible(pf.catB) || ballNear) {
                pf.active = false;
                pf.phase = PlayFight::Phase::none;
                pf.catA = pf.catB = -1;
                pf.cooldownUntil = t + randomRange(10.0, 16.0);
                return;
            }
            pf.phaseT += dt;
            if (pf.phase == PlayFight::Phase::boxSwat) {
                int beat = int(pf.phaseT / 0.38);
                if (beat > pf.swatBeat) {
                    pf.swatBeat = beat;
                    pf.lastSwatAt = t;
                    QPointF pa = posOf(pf.catA);
                    QPointF pb = posOf(pf.catB);
                    pf.swatPopPos = (pa + pb) * 0.5 + QPointF(0, -24.0 * k);
                    outSwat = true;
                }
            }
            if (pf.phaseT >= pf.phaseDur) {
                pf.phaseT = 0.0;
                switch (pf.phase) {
                case PlayFight::Phase::lockOn:
                    pf.phase = PlayFight::Phase::crabHop;
                    pf.phaseDur = randomRange(1.15, 1.50);
                    break;
                case PlayFight::Phase::crabHop:
                    pf.phase = PlayFight::Phase::boxSwat;
                    pf.phaseDur = randomRange(1.55, 2.15);
                    pf.swatBeat = 0;
                    pf.lastSwatAt = t;
                    pf.swatPopPos = (posOf(pf.catA) + posOf(pf.catB)) * 0.5 + QPointF(0, -24.0 * k);
                    outSwat = true;
                    break;
                case PlayFight::Phase::boxSwat:
                    pf.phase = PlayFight::Phase::tumble;
                    pf.phaseDur = randomRange(1.90, 2.55);
                    break;
                case PlayFight::Phase::tumble:
                    pf.phase = PlayFight::Phase::pause;
                    pf.phaseDur = randomRange(0.65, 0.90);
                    break;
                case PlayFight::Phase::pause:
                    pf.phase = PlayFight::Phase::chaseRev;
                    pf.phaseDur = randomRange(1.60, 2.20);
                    pf.topCat = (pf.topCat == pf.catA) ? pf.catB : pf.catA; // fluid role reversal!
                    break;
                case PlayFight::Phase::chaseRev:
                default:
                    pf.active = false;
                    pf.phase = PlayFight::Phase::none;
                    pf.catA = pf.catB = -1;
                    pf.cooldownUntil = t + randomRange(16.0, 26.0);
                    break;
                }
            }
            return;
        }

        if (!pf.demoForceTrigger && t < pf.cooldownUntil)
            return;
        std::vector<int> cands;
        for (int id : {0, 2, 1, 10, 11, 12, 13, 14, 15})
            if (isEligible(id))
                cands.push_back(id);
        if (cands.size() < 2)
            return;
        int bestA = -1, bestB = -1;
        double bestD = 1e9;
        for (size_t i = 0; i < cands.size(); ++i) {
            for (size_t j = i + 1; j < cands.size(); ++j) {
                QPointF pa = posOf(cands[i]), pb = posOf(cands[j]);
                double d = std::hypot(pb.x() - pa.x(), pb.y() - pa.y());
                bool inRange = pf.demoForceTrigger || (d >= 120.0 && d <= 560.0);
                if (inRange && d < bestD) {
                    bestD = d;
                    bestA = cands[i];
                    bestB = cands[j];
                }
            }
        }
        if (bestA < 0)
            return;
        pf.demoForceTrigger = false;
        pf.active = true;
        pf.phase = PlayFight::Phase::lockOn;
        pf.catA = bestA;
        pf.catB = bestB;
        pf.topCat = bestA;
        pf.phaseT = 0.0;
        pf.phaseDur = randomRange(0.85, 1.15);
        pf.swatBeat = 0;
        QPointF pa = posOf(bestA), pb = posOf(bestB);
        double ang = std::atan2(pb.y() - pa.y(), pb.x() - pa.x());
        if (std::abs(std::sin(ang)) > 0.65)
            ang = std::cos(ang) >= 0.0 ? 0.0 : PI;
        pf.arenaAngle = ang;
        QPointF mid = (pa + pb) * 0.5;
        double padX = std::min(viewW * .5, 110.0 * k);
        double minY = std::min(viewH * .5, 110.0 * k);
        double maxY = std::max(minY, viewH - 60.0 * k);
        mid = {std::clamp(mid.x(), padX, std::max(padX, viewW - padX)), std::clamp(mid.y(), minY, maxY)};
        pf.arenaCenter = avoidPonds(m, s, mid, k * 1.4, viewW, viewH);
    }
    static Pose makePondPeerPose(const Pose &base, float t) {
        Pose pp = base;
        pp.lift = 0.0f;
        pp.squash = -.06f;
        pp.hip = V3(-16.0f, 0.0f, 21.0f);
        pp.chest = V3(12.0f, 0.0f, 31.0f);
        pp.head = V3(24.0f, 0.0f, 44.0f);
        pp.headPitch = .20f + .03f * sin(t * 2.2f);
        pp.headYaw = .12f * sin(t * 1.6f);
        pp.headRoll = .05f * sin(t * 1.3f);
        pp.earBack = -.14f;
        pp.eyeOpen = 1.0f;
        pp.fl = V3(15.0f, 7.2f, 5.5f);
        pp.fr = V3(15.0f, -7.2f, 5.5f);
        pp.hl = V3(-15.0f, 8.8f, 5.0f);
        pp.hr = V3(-15.0f, -8.8f, 5.0f);
        pp.tailUp = .65f;
        pp.tailSide = .30f * sin(t * 3.1f);
        pp.tailCurl = .18f;
        return pp;
    }
    static Pose makePondClimbPose(const Pose &base, float p) {
        p = clamp01(p);
        Pose cp = base;
        if (p < .32f) {
            float u = smooth(p / .32f);
            cp.hip = V3(-16.0f, 0.0f, 21.0f - 4.0f * u);
            cp.chest = V3(12.0f - 3.0f * u, 0.0f, 31.0f + 6.0f * u);
            cp.head = V3(24.0f - 5.0f * u, 0.0f, 44.0f + 8.0f * u);
            cp.lift = 2.0f * u;
            cp.fl = V3(15.0f + 9.0f * u, 7.0f, 5.5f + 22.5f * u);
            cp.fr = V3(15.0f + 9.0f * u, -7.0f, 5.5f + 22.5f * u);
            cp.hl = V3(-16.0f, 8.6f, 5.0f);
            cp.hr = V3(-16.0f, -8.6f, 5.0f);
            cp.tailUp = .45f;
        } else if (p < .75f) {
            float u = (p - .32f) / .43f;
            float heave = sin(PI * u);
            float scr = sin(p * 18.0f);
            cp.hip = V3(-15.0f + u * 2.0f, 0.0f, 17.0f + 12.0f * u);
            cp.chest = V3(9.0f + 5.5f * u, 0.0f, 37.0f - 13.0f * u);
            cp.head = V3(19.0f + 8.5f * u, 0.0f, 52.0f - 23.0f * u);
            cp.lift = 2.0f + 20.0f * heave + 11.5f * u * (1.0f - heave);
            cp.fl = V3(21.0f - 5.0f * u, 7.0f, 22.0f - 16.0f * u);
            cp.fr = V3(21.0f - 5.0f * u, -7.0f, 22.0f - 16.0f * u);
            cp.hl = V3(-14.0f - 4.0f * scr, 8.6f, 5.0f + max(0.0f, scr) * 9.0f);
            cp.hr = V3(-14.0f + 4.0f * scr, -8.6f, 5.0f + max(0.0f, -scr) * 9.0f);
            cp.tailUp = .78f;
        } else {
            float u = smooth((p - .75f) / .25f);
            cp.hip = V3(-13.5f - .5f * u, 0.0f, 29.0f - 2.0f * u);
            cp.chest = V3(14.5f, 0.0f, 24.0f - 3.5f * u);
            cp.head = V3(27.5f + 1.0f * u, 0.0f, 29.0f - 6.5f * u);
            cp.lift = 13.5f;
            cp.fl = V3(15.0f, 7.0f, 6.0f);
            cp.fr = V3(15.0f, -7.0f, 6.0f);
            cp.hl = V3(-14.0f, 8.5f, 6.0f);
            cp.hr = V3(-14.0f, -8.5f, 6.0f);
            cp.tailUp = .88f;
        }
        cp.headPitch = p < .5f ? .18f : -.34f;
        cp.earBack = -.06f;
        cp.eyeOpen = 1.0f;
        cp.tailCurl = .14f;
        return cp;
    }
    static Pose makePondDismountPose(const Pose &base, float p) {
        p = clamp01(p);
        float arc = sin(PI * p);
        Pose dp = base;
        dp.lift = 13.5f * (1.0f - p) + 7.5f * arc;
        dp.squash = .08f * arc;
        dp.hip = V3(-14.0f, 0.0f, 25.0f);
        dp.chest = V3(13.0f, 0.0f, 24.0f);
        dp.head = V3(25.0f, 0.0f, 34.0f - 3.0f * p);
        dp.headPitch = -.18f * (1.0f - p);
        dp.fl = V3(16.0f + 5.0f * arc, 7.0f, 5.0f - 4.0f * p + 4.0f * arc);
        dp.fr = V3(16.0f + 5.0f * arc, -7.0f, 5.0f - 4.0f * p + 4.0f * arc);
        dp.hl = V3(-14.0f - 4.0f * arc, 8.5f, 6.0f + 4.0f * arc);
        dp.hr = V3(-14.0f - 4.0f * arc, -8.5f, 6.0f + 4.0f * arc);
        dp.tailUp = .65f - .25f * p;
        dp.tailCurl = .10f;
        return dp;
    }
    static Pose makePondDipPose(const Pose &base, float lookYaw, float dipAmt, bool dipRight, float shakeAmt = 0.0f) {
        Pose dp = base;
        dp.lift = 13.5f;
        dp.squash = -.04f;
        dp.hip = V3(-14.0f, 0.0f, 27.0f);
        dp.chest = V3(14.5f, 0.0f, 20.5f);
        dp.head = V3(28.5f, 0.0f, 22.5f);
        dp.headPitch = -.46f;
        dp.headYaw = clamp(lookYaw, -.45f, .45f);
        dp.headRoll = 0.0f;
        dp.earBack = -.10f;
        dp.eyeOpen = 1.0f;
        dp.hl = V3(-14.0f, 8.5f, 6.0f);
        dp.hr = V3(-14.0f, -8.5f, 6.0f);
        dp.tailBase = V3(-13.0f, 0.0f, -2.0f);
        dp.tailUp = .92f;
        dp.tailCurl = .16f;
        float pawY = dipRight ? -7.0f : 7.0f;
        V3 activePaw(14.0f, pawY, 5.5f);
        if (shakeAmt > 0.0f) {
            activePaw = V3(19.0f, pawY + sin(shakeAmt * 28.0f) * 4.5f, 15.0f);
        } else if (dipAmt > 0.0f) {
            if (dipAmt < .25f) {
                float u = smooth(dipAmt / .25f);
                activePaw = V3(14.0f + u * 6.0f, pawY, 5.5f + u * 10.5f);
            } else if (dipAmt < .62f) {
                float u = smooth((dipAmt - .25f) / .37f);
                activePaw = V3(20.0f + u * 13.0f, pawY, 16.0f - u * 29.0f);
            } else {
                float u = smooth((dipAmt - .62f) / .38f);
                activePaw = V3(33.0f - u * 19.0f, pawY, -13.0f + u * 18.5f);
            }
        }
        V3 bracedPaw(14.0f, -pawY, 5.5f);
        dp.fr = dipRight ? activePaw : bracedPaw;
        dp.fl = dipRight ? bracedPaw : activePaw;
        return dp;
    }
    static double boundLeapSpeed(float p) {
        if (p < .22f)
            return 320.0 + 180.0 * smooth(p / .22f);
        if (p < .78f)
            return 500.0 + 240.0 * sin(PI * (p - .22f) / .56f);
        return 500.0 - 180.0 * smooth((p - .78f) / .22f);
    }
    static Pose makeBoundPose(const Pose &base, float p) {
        float air = (p > .18f && p < .82f) ? sin(PI * (p - .18f) / .64f) : 0.0f;
        float gather = p <= .22f ? (1.0f - p / .22f) : (p >= .78f ? (p - .78f) / .22f : 0.0f);
        float swing = sin(p * 2.0f * PI);
        Pose bp = base;
        bp.hip = V3(-14.0f - 9.0f * air + 2.5f * gather, 0.0f, 25.0f + 3.5f * air);
        bp.chest = V3(10.0f + 7.5f * air - 1.5f * gather, 0.0f, 26.0f + 4.5f * air);
        bp.head = V3(23.5f + 7.5f * air - 1.5f * gather, 0.0f, 38.0f + 5.5f * air - 3.5f * gather);
        bp.lift = 13.5f * air;
        bp.squash = .11f * air - .10f * gather;
        bp.headYaw = 0.0f;
        bp.headPitch = .05f - .08f * gather + (p < .5f ? .06f * air : -.08f * air);
        bp.headRoll = 0.0f;
        bp.earBack = .55f + .22f * air;
        bp.eyeOpen = .86f;
        float frontExt = p < .78f ? air : 0.0f;
        float frontReachZ = (p > .18f && p < .68f) ? sin(PI * (p - .18f) / .50f) : 0.0f;
        float hindKick = (p > .16f && p < .76f) ? sin(PI * (p - .16f) / .60f) : 0.0f;
        bp.fl = V3(12.5f + 16.5f * frontExt, 6.6f, 5.0f + 8.5f * frontReachZ);
        bp.fr = V3(10.5f + 14.5f * frontExt, -6.6f, 5.0f + 7.0f * frontReachZ);
        bp.hl = V3(-8.0f - 19.0f * hindKick, 7.6f, 5.0f + 6.5f * hindKick);
        bp.hr = V3(-10.5f - 16.0f * hindKick, -7.6f, 5.0f + 5.5f * hindKick);
        bp.tailBase = V3(-12.5f, 0.0f, -1.5f);
        bp.tailUp = .12f + .24f * gather - .14f * air;
        bp.tailCurl = .06f;
        bp.tailSide = .14f * swing;
        bp.tailWave = .22f;
        return bp;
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
        bool movieActive = s.value("movieMode").toBool() || m.fullscreenActive;
        m.movieActive = movieActive;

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
            if (!freeRoam && !movieActive) {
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
        if (freeRoam || movieActive || !m.leftDown) {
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
        bool playingYarn = !movieActive && yarnOn && !headPetting && !bellyPlaying &&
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
            releasePondSlot(m, 0);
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
            releasePondSlot(m, 0);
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
        auto enterPond = [&](int preferredPond = -1) {
            int picked = -1;
            if (s.value("pondEnabled", true).toBool()) {
                if (preferredPond >= 0 && preferredPond < Motion::kMaxPonds && m.pondAt(preferredPond).active)
                    picked = preferredPond;
                else
                    picked = pickActivePondIndex(m);
            }
            if (picked < 0) {
                enterRoam(4.0, 7.0);
                return;
            }
            targetPondIdx = picked;
            targetPondSlot = claimPondSlot(m, 0, targetPondIdx, m.catPos);
            KoiPond &tp = m.pondAt(targetPondIdx);
            tp.fadeOutAt = -10;
            tp.lastVisitorAt = t;
            pondApproachPos = clampSpot(pickPondApproach(tp, targetPondSlot, k));
            pondPerch = clampSpot(pickPondPerch(tp, targetPondSlot, k));
            pondStage = PondStage::approach;
            pondStageT = 0;
            pawShaking = false;
            pawShakePhase = 0;
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
            ballAct = BallAct::pond;
            ballActT = 0;
            ballActDur = randomRange(25.0, 35.0);
            pondDabCooldown = randomRange(0.8, 1.5);
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            dismissStalkProp(m.stalkProp[0], t);
        };
        if (ballAct == BallAct::pond && m.pondAt(targetPondIdx).active) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            if (hasLastPond && (tp.pos != lastPondPos || tp.scale != lastPondScale)) {
                QPointF dPond = tp.pos - lastPondPos;
                pondApproachPos = clampSpot(pickPondApproach(tp, targetPondSlot, k));
                pondPerch = clampSpot(pickPondPerch(tp, targetPondSlot, k));
                if (pondStage == PondStage::perch)
                    m.catPos = pondPerch;
                else if (pondStage == PondStage::climb || pondStage == PondStage::dismount) {
                    climbFrom = clampSpot(climbFrom + dPond);
                    climbTo = pondStage == PondStage::climb ? pondPerch : pondApproachPos;
                }
            }
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
        } else {
            releasePondSlot(m, 0);
            if (m.pond.active) {
                lastPondPos = m.pond.pos;
                lastPondScale = m.pond.scale;
                hasLastPond = true;
            }
        }
        if (playingYarn && ballAct != BallAct::pond)
            ballSessionTimer += dt;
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
        bool wanderAllowed = !movieActive && !yarnOn && !headPetting && !bellyPlaying && !playingYarn &&
                             a.act != Act::fall && a.act != Act::purr &&
                             (freeRoam || (!m.held && idleSetting >= 12.0 && idleTime > 6.5 &&
                                           idleTime < sleepAfter - 4.0));

        if (m.demoTargetBall[0] >= 0 && m.demoTargetBall[0] < nBalls)
            targetBallIdx = m.demoTargetBall[0];
        QPointF curBall = m.ballPos(targetBallIdx);
        QPointF curBallVel = m.ballVel(targetBallIdx);
        double curBallZ = m.ballHeight(targetBallIdx);
        bool curBallGrabbed = m.ballGrabbed(targetBallIdx);
        double ballSpd = std::hypot(curBallVel.x(), curBallVel.y());
        QPointF focus = m.pos;
        double targetGap = gap;
        bool directSpot = false;
        bool wantBallStalk = justSawThrow;
        if (movieActive) {
            focus = clampSpot(QPointF(marginX + 18.0 * k, viewH - marginBottom - 4.0 * k));
            targetGap = 0;
            directSpot = true;
            hunt = Hunt::none;
            huntT = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hasWander = false;
            wanderUntil = -1;
            dismissStalkProp(m.stalkProp[0], t);
        } else if (playingYarn) {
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
            if (!curBallGrabbed && ballAct != BallAct::pond && m.demoForcePond[0] &&
                s.value("pondEnabled", true).toBool() && pickActivePondIndex(m) >= 0) {
                enterPond(0);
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
                if (!s.value("pondEnabled", true).toBool() || !m.pondAt(targetPondIdx).active) {
                    ballSessionTimer = 0;
                    ballSessionDur = randomRange(25.0, 35.0);
                    pondStage = PondStage::approach;
                    pawShaking = false;
                    enterRoam(3.5, 6.0);
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                } else {
                    KoiPond &tp = m.pondAt(targetPondIdx);
                    tp.lastVisitorAt = t;
                    tp.fadeOutAt = -10;
                    directSpot = true;
                    targetGap = 0;
                    if (pondStage == PondStage::approach) {
                        focus = pondApproachPos;
                        if (std::hypot(pondApproachPos.x() - m.catPos.x(), pondApproachPos.y() - m.catPos.y()) < 26.0 &&
                            smoothSpeed < 34.0) {
                            pondStageT += dt;
                            if (pondStageT >= .38) {
                                climbFrom = m.catPos;
                                climbTo = pondPerch;
                                pondStage = PondStage::climb;
                                pondStageT = 0;
                            }
                        } else {
                            pondStageT = 0;
                        }
                    } else if (pondStage == PondStage::climb) {
                        focus = pondPerch;
                        pondStageT += dt;
                        double p = std::clamp(pondStageT / .62, 0.0, 1.0);
                        m.catPos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                        m.catVel = {};
                        smoothSpeed = 0;
                        if (p >= 1.0) {
                            pondStage = PondStage::perch;
                            pondStageT = 0;
                            ballActT = 0;
                            pondDabCooldown = randomRange(.7, 1.4);
                        }
                    } else if (pondStage == PondStage::perch) {
                        focus = pondPerch;
                        m.catPos = pondPerch;
                        m.catVel = {};
                        smoothSpeed = 0;
                        ballActT += dt;
                        if (ballActT >= ballActDur) {
                            climbFrom = m.catPos;
                            climbTo = pondApproachPos;
                            pondStage = PondStage::dismount;
                            pondStageT = 0;
                            dipBurstLeft = 0;
                            pawShaking = false;
                        }
                    } else {
                        focus = pondApproachPos;
                        pondStageT += dt;
                        double p = std::clamp(pondStageT / .42, 0.0, 1.0);
                        m.catPos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                        m.catVel = {};
                        smoothSpeed = 0;
                        if (p >= 1.0) {
                            pondStage = PondStage::approach;
                            releasePondSlot(m, 0);
                            pondRestCooldown = t + 16.0;
                            ballSessionTimer = 0;
                            ballSessionDur = randomRange(25.0, 35.0);
                            enterRoam(4.0, 6.5);
                            focus = roamTarget;
                        }
                    }
                }
            } else if (!curBallGrabbed && ballAct == BallAct::roam) {
                focus = roamTarget;
                targetGap = 0;
                directSpot = true;
                ballActT += dt;
                if (ballActT >= ballActDur) {
                    int friendPond = (freeRoam && s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                         ? findFriendPondIndex(m, 0)
                                         : -1;
                    if (friendPond >= 0 && ballSessionTimer >= 4.0 && randomRange(0, 1) < .80) {
                        enterPond(friendPond);
                        focus = pondApproachPos;
                    } else if (freeRoam && s.value("pondEnabled", true).toBool() && t >= pondRestCooldown &&
                               pickActivePondIndex(m) >= 0 && ballSessionTimer >= ballSessionDur) {
                        enterPond(-1);
                        focus = pondApproachPos;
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
        for (int pi = 0; pi < Motion::kMaxPonds; ++pi)
            if (m.pondAt(pi).active)
                m.pondAt(pi).step(t, dt, m.pos, handSpd);
        bool typingNow = !movieActive && !buddyOn && !freeRoam && !playingYarn && m.typedAt >= 0 && t - m.typedAt < 2.5;
        bool ballWrestling = playingYarn && ballAct == BallAct::wrestle;
        bool reactDizzy = !movieActive && !freeRoam && newDizzy;
        bool reactHappy = !movieActive && !freeRoam && newHappy;
        bool reactRoll = !movieActive && !freeRoam && newRoll;
        bool activeRoll = !movieActive && !freeRoam && (t - m.roll < .32 && a.act == Act::roll);
        bool petBlocked = movieActive || freeRoam || m.held || dragging || ballWrestling || clickedLeft ||
                          clickedRight || clickedBoth || reactDizzy || newVoice || reactRoll || typingNow ||
                          hunt != Hunt::none || a.act == Act::fall || a.act == Act::roll;
        if (movieActive) {
            headPetting = false;
            bellyPlaying = false;
            bellyCharge = 0;
        }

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

        bool mainPlayFightEligible = playingYarn && !movieActive && !headPetting && !bellyPlaying &&
                                     ballAct != BallAct::pond && a.act != Act::fall && a.act != Act::purr;
        bool mainPlayFightBusy = m.held || dragging || curBallGrabbed || ballWrestling || clickedLeft ||
                                 clickedRight || clickedBoth || reactDizzy || reactHappy || newVoice || reactRoll;
        bool pfSwat = false;
        stepPlayFight(m, s, t, dt, viewport, mainPlayFightEligible, mainPlayFightBusy, pfSwat);
        out.playFightSwat = pfSwat;
        bool pfActiveMain = isCatInPlayFight(m.playFight, 0);
        out.playFighting = pfActiveMain;

        // Tiger stalk -> butt-wiggle -> pounce (and high-speed rush for ball stalks):
        // - In ball mode: long 5.0-9.5s stalk from afar with slow creeps, freezes, and butt-wiggle, then rush!
        // - In pointer mode: ONLY on a truly quick, far flick (never on casual movement).
        bool interruptHunt = pfActiveMain || m.held || dragging || curBallGrabbed || ballWrestling || directSpot ||
                             clickedLeft || clickedRight || clickedBoth || reactDizzy || reactHappy || newVoice ||
                             reactRoll || headPetting || bellyPlaying ||
                             a.act == Act::fall || a.act == Act::purr || a.act == Act::roll;
        bool farEnough = playingYarn ? (dist >= (m.demoForceStalkKind[0] != 0 ? 220.0 : 260.0))
                                     : (dist > std::max(480.0, gap + 420.0));
        bool sharpFlick = cursorSpeed > 2200.0 || distJump > 260.0;
        bool calmOrReverse = smoothSpeed < 220.0 || (m.catVel.x() * dx + m.catVel.y() * dy) < -50.0 * dist;
        bool ballStalkTrigger = playingYarn && ballAct == BallAct::chase &&
                                (wantBallStalk || m.demoForceStalkKind[0] != 0 || smoothSpeed < 220.0);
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
            stalkUseCover = false;
            if (!ballWrestling)
                dismissStalkProp(m.stalkProp[0], t);
        } else if (hunt == Hunt::none) {
            if (t >= huntCooldown && farEnough && (ballStalkTrigger || (!playingYarn && sharpFlick && calmOrReverse))) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = playingYarn;
                stalkDuration = playingYarn ? (m.demoStalkDur > 0.0 ? m.demoStalkDur : randomRange(5.0, 9.5))
                                            : (dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58));
                stalkStepPhase = 0;
                stalkCreepEnv = 0;
                stalkUseCover = false;
                rushTimer = 0;
                fromRush = false;
                m.catVel *= playingYarn ? .20 : .25;
                chasing = true;
                if (isBallStalk)
                    beginStalk(m.stalkProp[0], lastPropKind, stalkUseCover, stalkCoverSpot, m, s, m.catPos,
                               curBall, k, t, viewW, viewH, m.demoForceStalkKind[0]);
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
                stalkUseCover = false;
                dismissStalkProp(m.stalkProp[0], t);
            }
            if (hunt == Hunt::stalk && huntT >= stalkDuration) {
                stalkUseCover = false;
                if (m.stalkProp[0].active && m.stalkProp[0].kind == 4)
                    dismissStalkProp(m.stalkProp[0], t);
                double pounceRange = std::max(175.0, targetGap + 145.0 * k);
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                if (isBallStalk) {
                    fromRush = true;
                    batCooldown = 0;
                    if (dist > pounceRange) {
                        hunt = Hunt::bound;
                        huntT = 0;
                        boundPhase = 0.0f;
                        rushTimer = 4.5;
                        m.catVel = QPointF(ux * 360.0, uy * 360.0);
                    } else {
                        hunt = Hunt::pounce;
                        huntT = 0;
                        pounceDuration = .34;
                        huntCooldown = t + .15;
                        rushTimer = 1.2;
                        double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                        m.catVel = QPointF(ux * pSpd, uy * pSpd);
                    }
                } else {
                    hunt = Hunt::pounce;
                    huntT = 0;
                    pounceDuration = .24;
                    huntCooldown = t + .15;
                    m.catVel = QPointF(ux * 680.0, uy * 680.0);
                }
            }
        } else if (hunt == Hunt::bound) {
            double pounceRange = std::max(175.0, targetGap + 145.0 * k);
            huntT += dt;
            boundPhase += float(dt / .31);
            if (boundPhase >= 1.0f)
                boundPhase -= 1.0f;
            bool atFootplant = boundPhase <= .22f || boundPhase >= .78f;
            if ((dist <= pounceRange && atFootplant) || dist <= targetGap + 95.0) {
                hunt = Hunt::pounce;
                huntT = 0;
                pounceDuration = .34;
                huntCooldown = t + .15;
                rushTimer = 1.2;
                fromRush = true;
                batCooldown = 0;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                m.catVel = QPointF(ux * pSpd, uy * pSpd);
            } else if (huntT >= 4.2 || !playingYarn) {
                hunt = Hunt::none;
                huntCooldown = t + 1.2;
                isBallStalk = false;
                fromRush = false;
                rushTimer = 0;
                dismissStalkProp(m.stalkProp[0], t);
            }
        } else if (hunt == Hunt::pounce) {
            huntT += dt;
            if (!playingYarn && t >= huntCooldown && farEnough && distJump > 260.0) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = false;
                stalkDuration = dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58);
                m.catVel *= .25;
            } else if (huntT >= pounceDuration || dist < (playingYarn ? targetGap + 20.0 : gap + 20.0)) {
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
        double pfVmax = 0.0, pfOmega = 0.0;
        bool pfLockFace = false;
        float pfFaceHeading = wanted;
        if (pfActiveMain) {
            computePlayFightSteer(m, 0, k, viewW, viewH, s, goal, pfVmax, pfOmega, pfLockFace, pfFaceHeading);
            goal = steerAroundPonds(m, s, m.catPos, goal, k, viewW, viewH);
        } else if (directSpot) {
            goal = focus;
        } else if (dist > targetGap + 2.0) {
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            goal = clampSpot(QPointF(focus.x() - ux * targetGap, focus.y() - uy * targetGap));
        }
        bool pondOnRim = playingYarn && ballAct == BallAct::pond && pondStage != PondStage::approach;
        if (!pfActiveMain && !movieActive && !pondOnRim && !bellyPlaying && !ballWrestling && !headPetting) {
            goal = steerAroundPonds(m, s, m.catPos, goal, k, viewW, viewH);
        }

        double ex = goal.x() - m.catPos.x();
        double ey = goal.y() - m.catPos.y();
        double err = std::hypot(ex, ey);
        if (pfActiveMain)
            chasing = err > 8.0;

        // Heading: face the target while stalking/chasing; lock side profile during belly-play or ball wrestling.
        bool locked = (a.act == Act::fall || a.act == Act::purr) && !isFinished(a);
        bool facePondNow = playingYarn && ballAct == BallAct::pond && m.pondAt(targetPondIdx).active &&
                           (pondStage != PondStage::approach ||
                            std::hypot(pondApproachPos.x() - m.catPos.x(), pondApproachPos.y() - m.catPos.y()) < 26.0);
        if (pfActiveMain && pfLockFace && !locked) {
            wanted = pfFaceHeading;
        } else if (pfActiveMain && err > 8.0 && !locked) {
            wanted = float(std::atan2(-ey / .62, ex));
        } else if ((bellyPlaying || ballWrestling) && !locked) {
            float side = bellyPlaying ? bellySide : ballWrestleSide;
            wanted = side > 0 ? -2.96f : -.18f;
        } else if (facePondNow && !locked) {
            const KoiPond &tp = m.pondAt(targetPondIdx);
            wanted = float(std::atan2(-(tp.pos.y() - m.catPos.y()) / .62, tp.pos.x() - m.catPos.x()));
        } else if ((hunt != Hunt::none || (chasing && err > 6.0)) && !locked) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (playingYarn && dist > 1.0 && !locked) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (movieActive && err < 14.0 && smoothSpeed < 18.0 && !locked) {
            wanted = -0.34f;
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
            bool coverHide = isBallStalk && stalkUseCover;
            double wiggleStart = std::max(.4, stalkDuration - 1.35);
            if (isBallStalk) {
                if (coverHide && huntT < wiggleStart * .58) {
                    double perpX = -uy, perpY = ux;
                    double peek = sin(huntT * 1.9) * 10.0 * k;
                    QPointF hidePt = clampSpot(stalkCoverSpot + QPointF(perpX * peek, perpY * peek));
                    m.catVel = (hidePt - m.catPos) * 4.0;
                    m.catPos = clampSpot(m.catPos + m.catVel * dt);
                    stalkStepPhase += float(dt) * .6f;
                    stalkCreepEnv += (.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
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
        } else if (hunt == Hunt::bound) {
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            double leapSpd = boundLeapSpeed(boundPhase);
            QPointF desiredVel(ux * leapSpd, uy * leapSpd);
            m.catVel += (desiredVel - m.catVel) * (1 - std::exp(-16.0 * dt));
            m.catPos = clampSpot(m.catPos + m.catVel * dt);
            double spd = std::hypot(m.catVel.x(), m.catVel.y());
            double accel = (spd - smoothSpeed) / dt;
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
            if (m.stalkProp[0].active && m.stalkProp[0].kind == 5) {
                m.stalkProp[0].aimFrom = m.catPos + QPointF(ux * 14.0 * k, -18.0 * k);
                m.stalkProp[0].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                m.stalkProp[0].pos = m.stalkProp[0].aimTo;
                m.stalkProp[0].wiggle = 1.0;
            }
        } else if (hunt == Hunt::pounce && isBallStalk) {
            double remT = std::max(.08, pounceDuration - huntT);
            double pSpd = std::clamp((dist - targetGap * .25) / remT, 280.0, 660.0);
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            QPointF desiredVel(ux * pSpd, uy * pSpd);
            m.catVel += (desiredVel - m.catVel) * (1 - std::exp(-14.0 * dt));
            m.catPos = clampSpot(m.catPos + m.catVel * dt);
            double spd = std::hypot(m.catVel.x(), m.catVel.y());
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float((spd - 400.0) / 500.0), -.5f, 1.0f);
            if (m.stalkProp[0].active && m.stalkProp[0].kind == 5) {
                m.stalkProp[0].aimFrom = m.catPos + QPointF(ux * 14.0 * k, -18.0 * k);
                m.stalkProp[0].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                m.stalkProp[0].pos = m.stalkProp[0].aimTo;
                m.stalkProp[0].wiggle = 1.0;
            }
        } else if (bellyPlaying || ballWrestling || headPetting ||
                   (playingYarn && ballAct == BallAct::pond && pondStage != PondStage::approach)) {
            if (bellyPlaying || ballWrestling) {
                QPointF targetCat = bellyPlaying ? bellyTargetCatPos : ballWrestleCatPos;
                m.catPos = clampSpot(m.catPos + (targetCat - m.catPos) * (1 - std::exp(-10.0 * dt)));
                m.catVel = {};
                smoothSpeed = 0;
            } else if (playingYarn && ballAct == BallAct::pond && pondStage != PondStage::approach) {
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
            bool rushing = !playingYarn && hunt == Hunt::pounce;
            bool roamingNow = playingYarn && ballAct == BallAct::roam;
            double omega = pfActiveMain ? pfOmega
                                        : (rushing ? 12.0
                                                   : (dragging ? 13.0
                                                               : (movieActive ? 5.6
                                                                              : (roamingNow ? 4.2
                                                                                            : (directSpot ? 4.8 : (playingYarn ? 7.2 : 7.2))))));
            double vmax = pfActiveMain ? pfVmax
                                       : (rushing ? 1850.0
                                                  : (dragging ? 1500.0
                                                              : (movieActive ? 560.0
                                                                             : (roamingNow ? 190.0
                                                                                           : (directSpot ? 220.0 : (playingYarn ? 680.0 : (dist > 450.0 ? 1450.0 : 950.0)))))));
            double amax = pfActiveMain ? 3800.0
                                       : (rushing ? 16000.0
                                                  : (dragging ? 9500.0
                                                              : (movieActive ? 3000.0
                                                                             : (roamingNow ? 1000.0 : (directSpot ? 1200.0 : (playingYarn ? 4200.0 : 4600.0))))));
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
        if (!movieActive && !pondOnRim) {
            m.catPos = clampSpot(avoidPonds(m, s, m.catPos, k, viewW, viewH));
            if (m.stalkProp[0].active && m.stalkProp[0].kind == 4)
                m.stalkProp[0].pos = m.catPos + QPointF(0, 6.0 * k);
        }

        double unit = smoothSpeed / k; // rig units per second
        bool moving = unit > 24.0 || (chasing && err > 8.0);
        a.held = m.held;

        // Playful ball interactions: gentle roll/dribble, big launch, tackle-wrestle, then free-roam breaks.
        batCooldown = std::max(0.0, batCooldown - dt);
        bool swattedYarn = false;
        bool pondDab = false;
        bool pondActiveStage = playingYarn && ballAct == BallAct::pond && m.pondAt(targetPondIdx).active;
        bool pondLocked = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::perch ||
                                              pondStage == PondStage::dismount);
        bool pondPerchedNow = pondActiveStage && pondStage == PondStage::perch;
        bool pondClimbingNow = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::dismount);
        if (pondPerchedNow) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            int nearIdx = 0;
            double bestD = 1e9;
            for (int fi = 0; fi < int(tp.fish.size()); ++fi) {
                QPointF fp = tp.pos + QPointF(tp.fish[fi].x, tp.fish[fi].y) * tp.scale;
                double d = std::hypot(fp.x() - m.catPos.x(), fp.y() - m.catPos.y());
                if (d < bestD) {
                    bestD = d;
                    nearIdx = fi;
                }
            }
            const auto &fish = tp.fish[nearIdx];
            QPointF fp = tp.pos + QPointF(fish.x, fish.y) * tp.scale;
            float toFish = float(std::atan2(-(fp.y() - m.catPos.y()) / .62, fp.x() - m.catPos.x()));
            float targetLook = clamp(wrapAngle(toFish - a.heading), -.45f, .45f);
            pondLookYaw += (targetLook - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
            if (pawShaking) {
                pawShakePhase += float(dt);
                if (pawShakePhase >= .38f) {
                    pawShaking = false;
                    pawShakePhase = 0.0f;
                    pondDabCooldown = randomRange(1.8, 3.4);
                }
            } else if (dipBurstLeft > 0) {
                dipPhase += float(dt / .44);
                if (dipPhase >= .45f && !dipSplashFired) {
                    dipSplashFired = true;
                    Pose dp = makePondDipPose(a.pose, pondLookYaw, dipPhase, dipRight, 0.0f);
                    QPointF pawScr = rigPointToScreen(V3(33.0f, dipRight ? -7.0f : 7.0f, -12.0f), dp, a.heading,
                                                      m.catPos, k);
                    double safeS = std::max(.5, tp.scale);
                    double lx = std::clamp((pawScr.x() - tp.pos.x()) / safeS, -tp.rx * .85, tp.rx * .85);
                    double ly = std::clamp((pawScr.y() - tp.pos.y()) / safeS, -tp.ry * .85, tp.ry * .85);
                    tp.addRipple(lx, ly, t, 34.0, true);
                    out.pondSplash = true;
                    pondDab = true;
                }
                if (dipPhase >= 1.0f) {
                    dipBurstLeft--;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                    if (dipBurstLeft == 0) {
                        pawShaking = true;
                        pawShakePhase = 0.0f;
                    }
                }
            } else {
                pondDabCooldown -= dt;
                if (pondDabCooldown <= 0) {
                    dipBurstLeft = randomRange(0, 1) < .5 ? 2 : 3;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                }
            }
        } else {
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            pawShaking = false;
            pawShakePhase = 0.0f;
            pondLookYaw += (0.0f - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
        }
        bool pondPoseActive = pondLocked || (pondActiveStage && pondStage == PondStage::approach &&
                                             std::hypot(pondApproachPos.x() - m.catPos.x(),
                                                        pondApproachPos.y() - m.catPos.y()) < 26.0 &&
                                             smoothSpeed < 34.0);
        pondWeight += ((pondPoseActive ? 1.0f : 0.0f) - pondWeight) * float(1 - std::exp(-10.0 * dt));
        (void)pondDab;
        if (playingYarn && !curBallGrabbed && ballAct == BallAct::chase && hunt != Hunt::stalk &&
            hunt != Hunt::bound && dist < targetGap + 20.0 && curBallZ < 32.0 &&
            (batCooldown <= 0 || fromRush)) {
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
                if (ballBatsInRow >= chaseBurstLimit) {
                    int friendPond = (freeRoam && s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                         ? findFriendPondIndex(m, 0)
                                         : -1;
                    if (friendPond >= 0 && ballSessionTimer >= 6.0 && randomRange(0, 1) < .65)
                        enterPond(friendPond);
                    else
                        enterRoam(5.0, 9.0);
                }
            }
        }

        // Pick the move, most urgent first (matching upstream Follower.cs).
        float runThreshold = a.act == Act::run ? 175.0f : 235.0f;
        if (reactDizzy && !headPetting && !bellyPlaying) {
            a.heading = cos(a.heading) <= 0 ? -2.75f : -.4f;
            wanted = a.heading;
            a.play(Act::fall, true);
        } else if (clickedLeft) {
            a.play(Act::leftPaw, true);
        } else if (clickedRight) {
            a.play(Act::rightPaw, true);
        } else if (clickedBoth) {
            a.play(Act::bothPaws, true);
        } else if (swattedYarn) {
            a.play(pawRight ? Act::rightPaw : Act::leftPaw, true);
        } else if (dragging) {
            a.play(Act::drag);
        } else if (newVoice) {
            bool again = a.act == Act::meow;
            a.play(Act::meow, true);
            if (again)
                a.step(.13f);
        } else if (reactHappy && !headPetting && !bellyPlaying) {
            a.play(Act::purr, true);
        } else if (hasDuration(a.act) && !isFinished(a) &&
                   !(moving && (a.act == Act::stretch || a.act == Act::wake) && dist > 110 * k)) {
            // Let the active one-shot move play out naturally.
        } else if (reactRoll || activeRoll) {
            a.play(Act::roll);
        } else if (hunt == Hunt::stalk) {
            a.play(Act::idle);
        } else if (hunt == Hunt::bound || hunt == Hunt::pounce || rushTimer > 0) {
            a.play(Act::run);
        } else if (bellyPlaying || ballWrestling || headPetting || pondLocked) {
            a.play(Act::idle);
        } else if (moving) {
            if (a.act == Act::sleep && a.t > 1.5f && dist < 110 * k)
                a.play(Act::wake, true);
            else
                a.play(unit > runThreshold ? Act::run : Act::walk);
        } else if (movieActive && err < 14.0 && smoothSpeed < 18.0) {
            a.play(Act::sit);
        } else if (playingYarn && (ballAct == BallAct::roam || ballAct == BallAct::pond) &&
                   err < 18.0 && smoothSpeed < 16.0) {
            a.play(Act::sit);
        } else if (a.act == Act::sleep && idleTime < .15) {
            a.play(Act::wake, true);
        } else if (!movieActive && !freeRoam && idleTime > sleepAfter) {
            a.play(Act::sleep);
        } else if (t - m.sit < 1.2 || (!movieActive && !freeRoam && idleTime > std::min(5.0, idleSetting * .55))) {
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
        boundWeight += ((hunt == Hunt::bound ? 1.0f : 0.0f) - boundWeight) *
                       float(1 - std::exp(-(hunt == Hunt::bound ? 18.0 : 12.0) * dt));
        pounceWeight += ((hunt == Hunt::pounce ? 1.0f : 0.0f) - pounceWeight) *
                        float(1 - std::exp(-(hunt == Hunt::pounce ? 20.0 : 12.0) * dt));

        nowT = t;
        typedAt = m.typedAt;
        typeBeat = m.typeBeat;
        questionAt = m.questionAt;
        exclaimAt = m.exclaimAt;
        questionSide = m.questionSide;
        m.catHeading = a.heading;
        bool typingActive = !movieActive && !buddyOn && !freeRoam && !playingYarn && m.typedAt >= 0 && t - m.typedAt < 2.5 &&
                            !moving && hunt == Hunt::none &&
                            !headPetting && !bellyPlaying && !ballWrestling &&
                            a.act != Act::fall && a.act != Act::roll && !dragging;
        bool questionActive = !movieActive && m.questionAt >= 0 && t - m.questionAt < 1.5;
        bool exclaimActive = !movieActive && m.exclaimAt >= 0 && t - m.exclaimAt < 1.1;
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
        playFightWeight += ((pfActiveMain ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfActiveMain ? 10.0 : 9.0) * dt));
        bool movieSeated = movieActive && err < 16.0 && smoothSpeed < 20.0;
        bool pfCompNow = Player::isCatInPlayFight(m.playFight, 2);
        playFightWeight += ((pfCompNow ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfCompNow ? 10.0 : 9.0) * dt));
        movieWeight += ((movieSeated ? 1.0f : 0.0f) - movieWeight) *
                       float(1 - std::exp(-(movieSeated ? 6.0 : 9.0) * dt));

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

        // Subtle non-disruptive hover micro-reactions during free roam (ear flick, slight glance, seated scratch).
        double dCatCenter = std::hypot(m.pos.x() - torsoScreen.x(), m.pos.y() - torsoScreen.y());
        float targetGlance = 0.0f;
        if (movieActive) {
            earFlickAt = -10;
            earScratchAt = -10;
        } else if (freeRoam && !m.held && !ballWrestling && hunt != Hunt::bound && hunt != Hunt::pounce &&
                   rushTimer <= 0 && dCatCenter < 85.0 * k) {
            float toMouse = float(std::atan2(-(m.pos.y() - m.catPos.y()) / .62, m.pos.x() - m.catPos.x()));
            targetGlance = clamp(wrapAngle(toMouse - a.heading), -.22f, .22f);
            if (t >= subtleCooldown) {
                earFlickAt = t;
                if (ballAct == BallAct::roam && err < 18.0 && smoothSpeed < 16.0 && handSpd < 450.0 &&
                    randomRange(0, 1) < .65) {
                    earScratchAt = t;
                    earScratchDur = .95;
                    earScratchSide = cos(a.heading) <= 0 ? 1.0f : -1.0f;
                }
                subtleCooldown = t + randomRange(3.2, 5.5);
            }
        }
        // Glance up & lightly startle if a top-shelf prop drops nearby.
        float targetFallPitch = 0.0f;
        bool fallActive = !movieActive && m.lastFallAt >= 0 && t - m.lastFallAt < .85;
        if (fallActive && !bellyPlaying && !ballWrestling && hunt != Hunt::bound && hunt != Hunt::pounce) {
            double dFall = std::hypot(m.lastFallPos.x() - m.catPos.x(), m.lastFallPos.y() - m.catPos.y());
            if (dFall < 480.0) {
                float toFall = float(std::atan2(-(m.lastFallPos.y() - m.catPos.y()) / .62,
                                                m.lastFallPos.x() - m.catPos.x()));
                targetGlance = clamp(wrapAngle(toFall - a.heading), -.48f, .48f);
                double dyUp = m.catPos.y() - m.lastFallPos.y();
                targetFallPitch = dyUp > 20.0 ? clamp(float(dyUp / 600.0), .08f, .36f) : 0.0f;
                if (m.lastFallLanded && dFall < 340.0 && m.lastFallAt > seenFallLandAt) {
                    seenFallLandAt = m.lastFallAt;
                    fallStartleAt = t;
                    earFlickAt = t;
                }
            }
        }
        fallLookPitch += (targetFallPitch - fallLookPitch) * float(1 - std::exp(-9.0 * dt));
        subtleGlanceYaw += (targetGlance - subtleGlanceYaw) * float(1 - std::exp(-7.0 * dt));
        bool earFlickActive = !movieActive && earFlickAt >= 0 && t - earFlickAt < .38;
        bool earScratchActive = !movieActive && earScratchAt >= 0 && t - earScratchAt < earScratchDur &&
                                smoothSpeed < 20.0 && hunt == Hunt::none && !ballWrestling;
        bool fallStartleActive = !movieActive && fallStartleAt >= 0 && t - fallStartleAt < .48;

        bool anyBallActive = maxBallSpd > 5.0 || m.ballZ > .5 || m.grabbed ||
                             (m.ball2Ready && (m.ball2.z > .5 || m.ball2.grabbed));
        out.stalking = hunt == Hunt::stalk;
        out.bounding = hunt == Hunt::bound;
        out.pouncing = hunt == Hunt::pounce;
        out.roaming = playingYarn && ballAct == BallAct::roam;
        out.atPond = playingYarn && ballAct == BallAct::pond;
        out.pondClimbing = pondClimbingNow;
        out.pondPerched = pondPerchedNow;
        out.subtleReact = earFlickActive || earScratchActive || fallStartleActive;
        out.watchingMovie = movieActive;
        out.pettingHead = headPetting;
        out.bellyPlaying = bellyPlaying;
        out.asleep = !movieActive && a.act == Act::sleep && a.t > 1.0f && !moving && hunt == Hunt::none &&
                     !typingActive && !questionActive && !exclaimActive && !headPetting &&
                     !bellyPlaying && !ballWrestling && !fallStartleActive;
        if (movieActive) {
            out.active = moving || err > 10.0 || std::hypot(m.catVel.x(), m.catVel.y()) > 4.0 ||
                         movieWeight < .98f || m.stalkProp[0].active;
        } else {
            out.active = hunt != Hunt::none || rushTimer > 0 || stalkWeight > .02f || boundWeight > .02f ||
                         pounceWeight > .02f || moving || dragging || hasDuration(a.act) || a.act == Act::roll || playingYarn ||
                         hasWander || typingActive || questionActive || exclaimActive || bannerActive ||
                         typeWeight > .02f || headPetting || bellyPlaying || ballWrestling ||
                         headPetWeight > .02f || bellyWeight > .02f || ballWrestleWeight > .02f ||
                         earFlickActive || earScratchActive || fallLookPitch > .01f || fallStartleActive ||
                         anyBallActive || m.stalkProp[0].active ||
                         m.activePondCount() > 0 || pondClimbingNow || idleTime < 2.2 ||
                         std::hypot(m.catVel.x(), m.catVel.y()) > 2.0;
        }
        return out;
    }

    RigFrame buildLive(const Style &style, const Motion &m) {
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
        if (boundWeight > .01f) {
            pose = mixPose(pose, makeBoundPose(pose, boundPhase), boundWeight);
        }
        if (pounceWeight > .01f) {
            float p = clamp01(float(huntT / max(.1, pounceDuration)));
            float arc = sin(PI * p);
            float pawZ = 5.0f + 11.0f * arc;
            Pose pp = pose;
            pp.hip = V3(-20.0f, 0.0f, 27.0f + arc * 6.0f);
            pp.chest = V3(15.0f, 0.0f, 31.0f + arc * 7.0f);
            pp.head = V3(30.0f, 0.0f, 45.0f + arc * 4.0f);
            pp.fl = V3(28.0f + 3.0f * arc, 6.2f, pawZ);
            pp.fr = V3(28.0f + 3.0f * arc, -6.2f, pawZ);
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
            if (movieWeight < .2f && questionAt >= 0 && qt < 1.5) {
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
            if (movieWeight < .2f && exclaimAt >= 0 && et < 1.1) {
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
        if (playFightWeight > .01f) {
            applyPlayFightPose(m, 0, nowT, pose, playFightWeight, eyeMode);
        } else if (bellyWeight > .01f) {
            // Side-lying bunny-kick hug pose matching the user's photo: head upright/biting, paws hugging pocket.
            Pose bp = makeBellyPose(pose, bellySide, float(bellyT), kickEnv, kickPhase, biteChomp, pauseLook);
            pose = mixPose(pose, bp, bellyWeight);
            eyeMode = EyeMode::open;
        } else if (ballWrestleWeight > .01f) {
            Pose bp = makeBellyPose(pose, ballWrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp, pauseLook);
            pose = mixPose(pose, bp, ballWrestleWeight);
            eyeMode = EyeMode::open;
        } else if (pondWeight > .01f && hunt == Hunt::none) {
            Pose dp = pose;
            if (ballAct == BallAct::pond && pondStage == PondStage::climb)
                dp = makePondClimbPose(pose, float(std::clamp(pondStageT / .62, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::dismount)
                dp = makePondDismountPose(pose, float(std::clamp(pondStageT / .42, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::approach)
                dp = makePondPeerPose(pose, float(nowT));
            else
                dp = makePondDipPose(pose, pondLookYaw, dipBurstLeft > 0 ? dipPhase : 0.0f, dipRight,
                                     pawShaking ? pawShakePhase : 0.0f);
            pose = mixPose(pose, dp, pondWeight);
            eyeMode = EyeMode::open;
        } else if (movieWeight > .01f && headPetWeight <= .01f) {
            Pose mp = pose;
            mp.headPitch = .30f + .05f * sin(float(nowT) * .45f);
            mp.headYaw = .14f + .16f * sin(float(nowT) * .52f);
            mp.headRoll = .07f * sin(float(nowT) * .37f + .7f);
            mp.earBack = -.04f + .06f * sin(float(nowT) * .75f);
            mp.tailSide = -.55f + .22f * sin(float(nowT) * 1.15f);
            mp.tailUp = .18f;
            mp.tailWave = .12f;
            double mc = std::fmod(nowT, 8.2);
            if (mc > 7.4) {
                float mu = float((mc - 7.4) / .8);
                mp.mouth = max(mp.mouth, .24f * abs(sin(mu * 3.0f * PI)) * sin(mu * PI));
                mp.headPitch -= .06f * sin(mu * PI);
            }
            pose = mixPose(pose, mp, movieWeight);
        }
        bool wrestling = ballWrestleWeight > .01f;
        if (movieWeight < .2f && abs(subtleGlanceYaw) > .005f && !bellyPlaying && !wrestling && !headPetting) {
            pose.headYaw += subtleGlanceYaw * (stalkWeight > .2f ? .35f : .85f);
        }
        if (movieWeight < .2f && fallLookPitch > .005f && !bellyPlaying && !wrestling && !headPetting) {
            pose.headPitch += fallLookPitch;
        }
        if (movieWeight < .2f && fallStartleAt >= 0 && nowT - fallStartleAt < .45 && !bellyPlaying && !wrestling) {
            float arc = sin(PI * clamp01(float((nowT - fallStartleAt) / .30)));
            pose.head.z += 2.6f * arc;
            pose.earBack = clamp(pose.earBack - .22f * arc, -.15f, 1.0f);
        }
        if (movieWeight < .2f && earFlickAt >= 0 && nowT - earFlickAt < .38 && !bellyPlaying && !wrestling) {
            float u = float((nowT - earFlickAt) / .38);
            float ef = sin(PI * u) * (.65f + .35f * sin(u * 3.0f * PI));
            pose.earBack = clamp(pose.earBack + .32f * ef, -.15f, 1.0f);
            pose.headRoll += .06f * ef;
            pose.tailSide += .14f * ef;
        }
        if (movieWeight < .2f && earScratchAt >= 0 && nowT - earScratchAt < earScratchDur && smoothSpeed < 20.0 &&
            hunt == Hunt::none && !wrestling && !bellyPlaying && !headPetting) {
            float u = clamp01(float((nowT - earScratchAt) / earScratchDur));
            float w = smooth(u / .18f) * (1.0f - smooth((u - .80f) / .20f));
            float sc = sin(u * 24.0f);
            pose.headRoll += earScratchSide * .28f * w;
            pose.headPitch -= .10f * w;
            pose.earBack = clamp(pose.earBack + .38f * w, -.15f, 1.0f);
            V3 &paw = earScratchSide > 0 ? pose.hl : pose.hr;
            V3 scratchTarget(11.0f + sc * 2.4f, earScratchSide * 10.5f, 36.0f + sc * 3.2f);
            paw += (scratchTarget - paw) * w;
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

/** @brief Build a warm contrasting coat for the companion cat (Marmalade Tabby if Cat #1 is calico, else Calico). */
static Style makeCompanionStyle(const QVariantMap &s) {
    QVariantMap c;
    bool useMarmalade = s.value("pattern").toString() == "patches";
    c["animal"] = "cat";
    if (useMarmalade) {
        c["pattern"] = "tabby";
        c["fur"] = "E8994B";
        c["fur2"] = "FBF2E4";
        c["eye"] = "6BBF59";
        c["pupil"] = "171310";
        c["inner"] = "E9A49A";
        c["accessory"] = "collar";
        c["accessoryColor"] = "3B82F6";
    } else {
        c["pattern"] = "patches";
        c["fur"] = "FAF7F2";
        c["fur2"] = "D97A36";
        c["eye"] = "D9A43B";
        c["pupil"] = "171310";
        c["inner"] = "E9A7A7";
        c["accessory"] = "collar";
        c["accessoryColor"] = "E11D48";
    }
    c["outline"] = "FAFAF7";
    c["chub"] = 1.0;
    c["head"] = 1.0;
    c["ears"] = 1.0;
    c["tail"] = 1.0;
    c["fluff"] = 1.0;
    c["eyeSize"] = 1.0;
    c["pupilSize"] = .72;
    c["nose"] = true;
    c["whiteOutline"] = s.value("whiteOutline", false);
    return Style(c);
}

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
    using PondStage = Player::PondStage;
    Animator a{};
    double previous = -1, nowT = 0;
    Hunt hunt = Hunt::none;
    BallAct ballAct = BallAct::chase;
    double huntT = 0, stalkDuration = .54, pounceDuration = .24, huntCooldown = 0;
    double ballActT = 0, ballActDur = 0, batCooldown = 0;
    double wanderUntil = -1, spectateT = 0, spectateDur = 3.0, nextSpectate = 6.0;
    double typedAt = -10, questionAt = -10, exclaimAt = -10;
    double earFlickAt = -10, subtleCooldown = 0;
    float subtleGlanceYaw = 0.0f;
    float fallLookPitch = 0.0f;
    double fallStartleAt = -10, seenFallLandAt = -10;
    QPointF lastMousePos{}, downAt{};
    bool hasMousePos = false, dragging = false;
    double cursorSpeed = 0, lastDist = 0;
    unsigned int seenClick = 0;
    double lastDizzy = -2, lastHappy = -2, lastVoice = -2, lastRoll = -2;
    double nextStretch = 12;
    float stalkWeight = 0, boundWeight = 0, pounceWeight = 0, typeWeight = 0, typePulse = 0, wrestleWeight = 0, movieWeight = 0, playFightWeight = 0;
    float boundPhase = 0;
    float kickEnv = 0, kickPhase = 0, pauseLook = 0, biteChomp = 0, wrestleSide = 1.0f;
    float spectateYaw = 0, spectatePitch = 0, spectateRoll = 0, wanted = -2.35f;
    double smoothSpeed = 0;
    int ballBatsInRow = 0;
    int targetBallIdx = 0;
    int chaseBurstLimit = 2;
    int lastPropKind = 0;
    double chaseTimer = 0, rushTimer = 0, pondDabCooldown = 0;
    double ballSessionTimer = 0, ballSessionDur = 30.0;
    float pondWeight = 0, pondLookYaw = 0, dipPhase = 0;
    int dipBurstLeft = 0;
    bool dipRight = false, dipSplashFired = false, hasLastPond = false;
    PondStage pondStage = PondStage::approach;
    int targetPondIdx = 0;
    int targetPondSlot = 0;
    double pondStageT = 0, lastPondScale = 1.0, pondRestCooldown = 0;
    float pawShakePhase = 0.0f;
    bool pawShaking = false;
    QPointF pondApproachPos{}, climbFrom{}, climbTo{};
    double seenThrowAt[2] = {-10, -10};
    bool isBallStalk = false, fromRush = false;
    bool stalkUseCover = false;
    QPointF stalkCoverSpot{};
    float stalkStepPhase = 0, stalkCreepEnv = 0;
    QPointF roamTarget{}, pondPerch{}, lastPondPos{};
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
        earFlickAt = -10;
        subtleCooldown = 0;
        subtleGlanceYaw = 0.0f;
        fallLookPitch = 0.0f;
        fallStartleAt = -10;
        seenFallLandAt = -10;
        stalkUseCover = false;
        stalkCoverSpot = {};
        lastMousePos = {};
        downAt = {};
        hasMousePos = false;
        dragging = false;
        cursorSpeed = 0;
        lastDist = 0;
        seenClick = 0;
        lastDizzy = -2;
        lastHappy = -2;
        lastVoice = -2;
        lastRoll = -2;
        nextStretch = 12;
        stalkWeight = 0;
        boundWeight = 0;
        boundPhase = 0;
        pounceWeight = 0;
        pounceDuration = .24;
        typeWeight = 0;
        typePulse = 0;
        wrestleWeight = 0;
        movieWeight = 0;
        kickEnv = 0;
        kickPhase = 0;
        pauseLook = 0;
        biteChomp = 0;
        spectateYaw = 0;
        spectatePitch = 0;
        spectateRoll = 0;
        smoothSpeed = 0;
        ballBatsInRow = 0;
        targetBallIdx = 0;
        chaseBurstLimit = 2;
        lastPropKind = 0;
        chaseTimer = 0;
        rushTimer = 0;
        pondDabCooldown = 0;
        ballSessionTimer = 0;
        ballSessionDur = 30.0;
        pondWeight = 0;
        pondLookYaw = 0;
        dipPhase = 0;
        dipBurstLeft = 0;
        dipRight = false;
        dipSplashFired = false;
        hasLastPond = false;
        lastPondPos = {};
        pondStage = PondStage::approach;
        targetPondIdx = 0;
        targetPondSlot = 0;
        pondStageT = 0;
        lastPondScale = 1.0;
        pondRestCooldown = 0;
        pawShakePhase = 0.0f;
        pawShaking = false;
        pondApproachPos = {};
        climbFrom = {};
        climbTo = {};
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

    BuddyStep step(Motion &m, const QVariantMap &s, double t, QSize viewport, int mainWrestleBallIdx,
                   int compWrestleBallIdx) {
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
        bool movieActive = s.value("movieMode").toBool() || m.fullscreenActive;
        if (m.buddyReady && m.buddyAtDesk && !movieActive &&
            (m.draggingDesk || (hasLastDesk && m.buddyDesk != lastBuddyDesk))) {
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
            lastMousePos = m.pos;
            hasMousePos = true;
            cursorSpeed = 0;
            lastDist = std::hypot(m.pos.x() - m.buddyPos.x(), m.pos.y() - m.buddyPos.y());
            seenClick = m.clickSeq;
            lastDizzy = m.dizzy;
            lastHappy = m.happy;
            lastVoice = m.voice;
            lastRoll = m.roll;
            nextStretch = 12 + randomRange(0, 5);
        }

        double rawJump = hasMousePos ? std::hypot(m.pos.x() - lastMousePos.x(), m.pos.y() - lastMousePos.y())
                                     : 0.0;
        double instCursorSpd = rawJump / dt;
        cursorSpeed += (instCursorSpd - cursorSpeed) * (1 - std::exp(-18.0 * dt));
        if (instCursorSpd > cursorSpeed)
            cursorSpeed = instCursorSpd;
        lastMousePos = m.pos;
        hasMousePos = true;

        typedAt = m.typedAt;
        typeBeat = m.typeBeat;
        questionAt = m.questionAt;
        exclaimAt = m.exclaimAt;
        questionSide = m.questionSide;

        int nBalls = m.activeBalls();
        targetBallIdx = std::clamp(targetBallIdx, 0, nBalls - 1);
        bool yarnOn = s.value("yarn").toBool();
        int buddyMode = s.value("buddyMode").toInt();
        if (buddyMode == 0 && s.value("buddyPlay").toBool())
            buddyMode = 2;
        buddyMode = std::clamp(buddyMode, 0, 2);
        bool buddyFollow = !movieActive && (buddyMode == 1);
        bool buddyPlay = !movieActive && (buddyMode == 2);
        bool deskMode = !movieActive && (buddyMode == 0);
        double mainSpd = std::hypot(m.catVel.x(), m.catVel.y());
        bool typingNow = m.typedAt >= 0 && t - m.typedAt < 2.2;
        bool swattedYarn = false;
        ballWrestling = false;

        bool clickedLeft = false, clickedRight = false, clickedBoth = false;
        if (m.clickSeq != seenClick) {
            seenClick = m.clickSeq;
            if (buddyFollow) {
                if (m.clickButton == 0) {
                    clickedLeft = true;
                    downAt = m.pos;
                } else if (m.clickButton == 1) {
                    clickedRight = true;
                } else {
                    clickedBoth = true;
                }
            }
        }
        if (!buddyFollow || !m.leftDown) {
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
        bool reactDizzy = buddyFollow && newDizzy;
        bool reactHappy = buddyFollow && newHappy;
        bool reactRoll = buddyFollow && newRoll;
        bool activeRoll = buddyFollow && (t - m.roll < .32 && a.act == Act::roll);
        double idleTime = std::max(0.0, t - std::max({m.last, m.tap, m.roll, m.voice}));
        double idleSetting = std::max(2.0, s.value("idle", 6.0).toDouble());
        double sleepAfter = yarnOn ? std::max(idleSetting, 45.0) : idleSetting;
        auto isWrestled = [&](int idx) {
            return idx >= 0 && (idx == mainWrestleBallIdx || idx == compWrestleBallIdx);
        };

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
        auto pickTargetBall = [&](int avoidA, int avoidB, int preferDifferentFrom) {
            std::vector<int> farBalls, freeBalls;
            for (int i = 0; i < nBalls; ++i) {
                if (m.ballGrabbed(i) || i == avoidA || i == avoidB)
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
            Player::releasePondSlot(m, 1);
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
        auto enterPond = [&](int preferredPond = -1) {
            int picked = -1;
            if (s.value("pondEnabled", true).toBool()) {
                if (preferredPond >= 0 && preferredPond < Motion::kMaxPonds && m.pondAt(preferredPond).active)
                    picked = preferredPond;
                else
                    picked = Player::pickActivePondIndex(m);
            }
            if (picked < 0) {
                enterRoam(4.0, 7.0);
                return;
            }
            targetPondIdx = picked;
            targetPondSlot = Player::claimPondSlot(m, 1, targetPondIdx, m.buddyPos);
            KoiPond &tp = m.pondAt(targetPondIdx);
            tp.fadeOutAt = -10;
            tp.lastVisitorAt = t;
            pondApproachPos = clampSpot(Player::pickPondApproach(tp, targetPondSlot, bk));
            pondPerch = clampSpot(Player::pickPondPerch(tp, targetPondSlot, bk));
            pondStage = PondStage::approach;
            pondStageT = 0;
            pawShaking = false;
            pawShakePhase = 0;
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
            ballAct = BallAct::pond;
            ballActT = 0;
            ballActDur = randomRange(25.0, 35.0);
            pondDabCooldown = randomRange(0.8, 1.5);
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            Player::dismissStalkProp(m.stalkProp[1], t);
        };
        if (ballAct == BallAct::pond && m.pondAt(targetPondIdx).active) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            if (hasLastPond && (tp.pos != lastPondPos || tp.scale != lastPondScale)) {
                QPointF dPond = tp.pos - lastPondPos;
                pondApproachPos = clampSpot(Player::pickPondApproach(tp, targetPondSlot, bk));
                pondPerch = clampSpot(Player::pickPondPerch(tp, targetPondSlot, bk));
                if (pondStage == PondStage::perch)
                    m.buddyPos = pondPerch;
                else if (pondStage == PondStage::climb || pondStage == PondStage::dismount) {
                    climbFrom = clampSpot(climbFrom + dPond);
                    climbTo = pondStage == PondStage::climb ? pondPerch : pondApproachPos;
                }
            }
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
        } else {
            Player::releasePondSlot(m, 1);
            if (m.pond.active) {
                lastPondPos = m.pond.pos;
                lastPondScale = m.pond.scale;
                hasLastPond = true;
            }
        }
        if (buddyPlay && yarnOn && !movieActive && ballAct != BallAct::pond)
            ballSessionTimer += dt;
        Player::tickStalkProp(m.stalkProp[1], t);
        if (movieActive || !buddyPlay || !yarnOn)
            Player::dismissStalkProp(m.stalkProp[1], t);

        bool justSawThrow = false;
        for (int i = 0; i < nBalls; ++i) {
            double ta = m.ballThrownTime(i);
            if (ta >= 0 && ta > seenThrowAt[i]) {
                seenThrowAt[i] = ta;
                if (!movieActive && buddyPlay && yarnOn && t - ta < .85 && ballAct != BallAct::wrestle &&
                    !isWrestled(i)) {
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

        // If another cat is wrestling our target ball, switch to the other free ball when available.
        bool watchingMain = false;
        if (!movieActive && buddyPlay && yarnOn && ballAct != BallAct::wrestle && isWrestled(targetBallIdx)) {
            int other = (nBalls > 1) ? (1 - targetBallIdx) : -1;
            if (other >= 0 && !m.ballGrabbed(other) && !isWrestled(other))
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
        bool deskActiveTyping = false;

        if (movieActive) {
            m.buddyAtDesk = false;
            spectating = false;
            deskActiveTyping = false;
            hunt = Hunt::none;
            huntT = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            ballWrestling = false;
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            hasWander = false;
            Player::dismissStalkProp(m.stalkProp[1], t);
            bool compOn = s.value("companion", true).toBool();
            double unitS = std::max(k, bk);
            double seat1X = std::clamp(64.0 * k, 46.0 * k, viewW - 46.0 * k);
            focus = clampSpot(QPointF(seat1X + (compOn ? 120.0 : 66.0) * unitS, viewH - marginBottom - 2.0 * bk));
            targetGap = 0;
            directSpot = true;
        } else if (buddyFollow) {
            m.buddyAtDesk = false;
            spectating = false;
            deskActiveTyping = false;
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hasWander = false;
            Player::dismissStalkProp(m.stalkProp[1], t);
            double gap = std::max(0.0, s.value("distance").toDouble()) * bk;
            bool mainFollows = !s.value("freeRoam").toBool();
            focus = m.pos;
            targetGap = gap + (mainFollows ? 24.0 * bk : 8.0 * bk);
            directSpot = false;
        } else if (deskMode) {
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
                        !isWrestled(1 - targetBallIdx) && ballAct == BallAct::chase) {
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
                    if (!s.value("pondEnabled", true).toBool() || !m.pondAt(targetPondIdx).active) {
                        ballSessionTimer = 0;
                        ballSessionDur = randomRange(25.0, 35.0);
                        pondStage = PondStage::approach;
                        pawShaking = false;
                        enterRoam(3.5, 6.0);
                        focus = roamTarget;
                        targetGap = 0;
                        directSpot = true;
                    } else {
                        KoiPond &tp = m.pondAt(targetPondIdx);
                        tp.lastVisitorAt = t;
                        tp.fadeOutAt = -10;
                        directSpot = true;
                        targetGap = 0;
                        if (pondStage == PondStage::approach) {
                            focus = pondApproachPos;
                            if (std::hypot(pondApproachPos.x() - m.buddyPos.x(),
                                           pondApproachPos.y() - m.buddyPos.y()) < 26.0 &&
                                smoothSpeed < 34.0) {
                                pondStageT += dt;
                                if (pondStageT >= .38) {
                                    climbFrom = m.buddyPos;
                                    climbTo = pondPerch;
                                    pondStage = PondStage::climb;
                                    pondStageT = 0;
                                }
                            } else {
                                pondStageT = 0;
                            }
                        } else if (pondStage == PondStage::climb) {
                            focus = pondPerch;
                            pondStageT += dt;
                            double p = std::clamp(pondStageT / .62, 0.0, 1.0);
                            m.buddyPos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                            m.buddyVel = {};
                            smoothSpeed = 0;
                            if (p >= 1.0) {
                                pondStage = PondStage::perch;
                                pondStageT = 0;
                                ballActT = 0;
                                pondDabCooldown = randomRange(.7, 1.4);
                            }
                        } else if (pondStage == PondStage::perch) {
                            focus = pondPerch;
                            m.buddyPos = pondPerch;
                            m.buddyVel = {};
                            smoothSpeed = 0;
                            ballActT += dt;
                            if (ballActT >= ballActDur) {
                                climbFrom = m.buddyPos;
                                climbTo = pondApproachPos;
                                pondStage = PondStage::dismount;
                                pondStageT = 0;
                                dipBurstLeft = 0;
                                pawShaking = false;
                            }
                        } else {
                            focus = pondApproachPos;
                            pondStageT += dt;
                            double p = std::clamp(pondStageT / .42, 0.0, 1.0);
                            m.buddyPos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                            m.buddyVel = {};
                            smoothSpeed = 0;
                            if (p >= 1.0) {
                                pondStage = PondStage::approach;
                                Player::releasePondSlot(m, 1);
                                pondRestCooldown = t + 16.0;
                                ballSessionTimer = 0;
                                ballSessionDur = randomRange(25.0, 35.0);
                                enterRoam(4.0, 6.5);
                                focus = roamTarget;
                            }
                        }
                    }
                } else if (!curBallGrabbed && ballAct == BallAct::roam) {
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                    ballActT += dt;
                    if (ballActT >= ballActDur) {
                        int friendPond = (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                             ? Player::findFriendPondIndex(m, 1)
                                             : -1;
                        if (friendPond >= 0 && ballSessionTimer >= 4.0 && randomRange(0, 1) < .80) {
                            enterPond(friendPond);
                            focus = pondApproachPos;
                        } else if (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown &&
                                   Player::pickActivePondIndex(m) >= 0 && ballSessionTimer >= ballSessionDur) {
                            enterPond(-1);
                            focus = pondApproachPos;
                        } else {
                            int nextIdx = pickTargetBall(mainWrestleBallIdx, compWrestleBallIdx, targetBallIdx);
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
        double distJump = dist - lastDist;
        lastDist = dist;

        // Pointer quick-flick stalk->pounce in follow mode, or long 5.0-9.5s ball stalk->bound->pounce in Play mode.
        bool canBallStalk = buddyPlay && yarnOn && !curBallGrabbed && !watchingMain &&
                            !ballWrestling && ballAct == BallAct::chase;
        bool canPointerStalk = buddyFollow && !m.held && !dragging && !reactDizzy && !newVoice && !reactRoll &&
                               a.act != Act::fall && a.act != Act::roll;
        bool canHunt = canBallStalk || canPointerStalk;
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
        if (!canHunt) {
            if (hunt != Hunt::none) {
                hunt = Hunt::none;
                huntT = 0;
                isBallStalk = false;
                stalkUseCover = false;
            }
            if (!ballWrestling)
                Player::dismissStalkProp(m.stalkProp[1], t);
        } else if (hunt == Hunt::none) {
            bool ballTrigger = canBallStalk && dist >= 260.0 && (wantBallStalk || smoothSpeed < 220.0);
            bool farEnough = dist > std::max(480.0, targetGap + 420.0);
            bool sharpFlick = cursorSpeed > 2200.0 || distJump > 260.0;
            bool calmOrReverse = smoothSpeed < 220.0 || (m.buddyVel.x() * dx + m.buddyVel.y() * dy) < -50.0 * dist;
            bool ptrTrigger = canPointerStalk && farEnough && sharpFlick && calmOrReverse;
            if (t >= huntCooldown && (ballTrigger || ptrTrigger)) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = ballTrigger;
                stalkDuration = isBallStalk ? (m.demoStalkDur > 0.0 ? m.demoStalkDur : randomRange(5.0, 9.5))
                                            : (dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58));
                stalkStepPhase = 0;
                stalkCreepEnv = 0;
                stalkUseCover = false;
                rushTimer = 0;
                fromRush = false;
                m.buddyVel *= isBallStalk ? .20 : .25;
                chasing = true;
                if (isBallStalk)
                    Player::beginStalk(m.stalkProp[1], lastPropKind, stalkUseCover, stalkCoverSpot, m, s,
                                       m.buddyPos, curBall, bk, t, viewW, viewH, m.demoForceStalkKind[1]);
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
            } else if (dist < targetGap + 85.0) {
                hunt = Hunt::none;
                huntT = 0;
                stalkUseCover = false;
                Player::dismissStalkProp(m.stalkProp[1], t);
            }
            if (hunt == Hunt::stalk && huntT >= stalkDuration) {
                stalkUseCover = false;
                if (m.stalkProp[1].active && m.stalkProp[1].kind == 4)
                    Player::dismissStalkProp(m.stalkProp[1], t);
                double pounceRange = std::max(175.0, targetGap + 145.0 * bk);
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                if (isBallStalk) {
                    fromRush = true;
                    batCooldown = 0;
                    if (dist > pounceRange) {
                        hunt = Hunt::bound;
                        huntT = 0;
                        boundPhase = 0.0f;
                        rushTimer = 4.5;
                        m.buddyVel = QPointF(ux * 360.0, uy * 360.0);
                    } else {
                        hunt = Hunt::pounce;
                        huntT = 0;
                        pounceDuration = .34;
                        huntCooldown = t + .15;
                        rushTimer = 1.2;
                        double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                        m.buddyVel = QPointF(ux * pSpd, uy * pSpd);
                    }
                } else {
                    hunt = Hunt::pounce;
                    huntT = 0;
                    pounceDuration = .24;
                    huntCooldown = t + .15;
                    m.buddyVel = QPointF(ux * 680.0, uy * 680.0);
                }
            }
        } else if (hunt == Hunt::bound) {
            double pounceRange = std::max(175.0, targetGap + 145.0 * bk);
            huntT += dt;
            boundPhase += float(dt / .31);
            if (boundPhase >= 1.0f)
                boundPhase -= 1.0f;
            bool atFootplant = boundPhase <= .22f || boundPhase >= .78f;
            if ((dist <= pounceRange && atFootplant) || dist <= targetGap + 95.0) {
                hunt = Hunt::pounce;
                huntT = 0;
                pounceDuration = .34;
                huntCooldown = t + .15;
                rushTimer = 1.2;
                fromRush = true;
                batCooldown = 0;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                m.buddyVel = QPointF(ux * pSpd, uy * pSpd);
            } else if (huntT >= 4.2 || !buddyPlay || !yarnOn) {
                hunt = Hunt::none;
                huntCooldown = t + 1.2;
                isBallStalk = false;
                fromRush = false;
                rushTimer = 0;
                Player::dismissStalkProp(m.stalkProp[1], t);
            }
        } else if (hunt == Hunt::pounce) {
            huntT += dt;
            if (canPointerStalk && !isBallStalk && t >= huntCooldown &&
                dist > std::max(480.0, targetGap + 420.0) && distJump > 260.0) {
                hunt = Hunt::stalk;
                huntT = 0;
                stalkDuration = dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58);
                m.buddyVel *= .25;
            } else if (huntT >= pounceDuration || dist < targetGap + 20.0) {
                hunt = Hunt::none;
                huntCooldown = t + (isBallStalk ? 1.4 : .12);
                isBallStalk = false;
            }
        }

        if (m.buddyAtDesk) {
            chasing = false;
            float lookYaw = 0.0f, lookPitch = 0.0f, lookRoll = 0.0f;
            if (deskActiveTyping) {
                wanted = -2.35f;
            } else {
                QPointF lookAt = m.pos;
                if (spectating && t - m.last >= 3.5) {
                    lookAt = m.catPos;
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
                }
                if (m.lastFallAt >= 0 && t - m.lastFallAt < .85) {
                    double dFallDesk = std::hypot(m.lastFallPos.x() - m.buddyDesk.x(),
                                                  m.lastFallPos.y() - m.buddyDesk.y());
                    if (dFallDesk < 560.0)
                        lookAt = m.lastFallPos;
                }
                double ldx = lookAt.x() - m.buddyPos.x();
                double ldy = lookAt.y() - (m.buddyPos.y() - 32.0 * bk);
                float toTarget = float(std::atan2(-ldy / .62, ldx));
                wanted = -2.35f + clamp(wrapAngle(toTarget + 2.35f), -.85f, 1.35f);
                lookYaw = clamp(wrapAngle(toTarget - a.heading), -.82f, .82f);
                double horizD = std::max(80.0, std::hypot(ldx, ldy));
                lookPitch = clamp(float(-ldy / horizD * 0.42), -.26f, .36f);
                lookPitch = clamp(lookPitch + fallLookPitch * .85f, -.26f, .48f);
                lookRoll = clamp(lookYaw * 0.16f, -.14f, .14f);
            }
            spectateYaw += (lookYaw - spectateYaw) * float(1 - std::exp(-10.0 * dt));
            spectatePitch += (lookPitch - spectatePitch) * float(1 - std::exp(-10.0 * dt));
            spectateRoll += (lookRoll - spectateRoll) * float(1 - std::exp(-10.0 * dt));
            float turn = wrapAngle(wanted - a.heading);
            float stepAng = clamp(turn * float(1 - std::exp(-9.5 * dt)), -9.5f * float(dt), 9.5f * float(dt));
            a.heading = wrapAngle(a.heading + stepAng);
            a.turnRate += (stepAng / float(dt) - a.turnRate) * float(1 - std::exp(-14 * dt));
            a.push = 0;
        } else {
            spectateYaw += (0.0f - spectateYaw) * float(1 - std::exp(-10.0 * dt));
            spectatePitch += (0.0f - spectatePitch) * float(1 - std::exp(-10.0 * dt));
            spectateRoll += (0.0f - spectateRoll) * float(1 - std::exp(-10.0 * dt));
            double startThresh = directSpot ? 12.0 : targetGap + 12.0;
            double stopThresh = directSpot ? 4.0 : targetGap + 4.0;
            if (hunt != Hunt::none || (!ballWrestling && dist > startThresh))
                chasing = true;
            else if (ballWrestling || (dist <= stopThresh && smoothSpeed < 22.0))
                chasing = false;

            bool pfActiveBuddy = Player::isCatInPlayFight(m.playFight, 1);
            QPointF goal = m.buddyPos;
            double pfVmax = 0.0, pfOmega = 0.0;
            bool pfLockFace = false;
            float pfFaceHeading = wanted;
            if (pfActiveBuddy) {
                Player::computePlayFightSteer(m, 1, bk, viewW, viewH, s, goal, pfVmax, pfOmega, pfLockFace,
                                              pfFaceHeading);
                goal = Player::steerAroundPonds(m, s, m.buddyPos, goal, bk, viewW, viewH);
            } else if (directSpot) {
                goal = focus;
            } else if (dist > targetGap + 2.0) {
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                goal = clampSpot(QPointF(focus.x() - ux * targetGap, focus.y() - uy * targetGap));
            }
            bool pondOnRim = buddyPlay && yarnOn && ballAct == BallAct::pond && pondStage != PondStage::approach;
            if (!pfActiveBuddy && !movieActive && !pondOnRim && !ballWrestling) {
                goal = Player::steerAroundPonds(m, s, m.buddyPos, goal, bk, viewW, viewH);
            }
            double ex = goal.x() - m.buddyPos.x();
            double ey = goal.y() - m.buddyPos.y();
            double err = std::hypot(ex, ey);
            if (pfActiveBuddy)
                chasing = err > 8.0;

            bool facePondNow = buddyPlay && yarnOn && ballAct == BallAct::pond && m.pondAt(targetPondIdx).active &&
                               (pondStage != PondStage::approach ||
                                std::hypot(pondApproachPos.x() - m.buddyPos.x(),
                                           pondApproachPos.y() - m.buddyPos.y()) < 26.0);
            if (pfActiveBuddy && pfLockFace) {
                wanted = pfFaceHeading;
            } else if (pfActiveBuddy && err > 8.0) {
                wanted = float(std::atan2(-ey / .62, ex));
            } else if (ballWrestling) {
                wanted = wrestleSide > 0 ? -2.96f : -.18f;
            } else if (facePondNow) {
                const KoiPond &tp = m.pondAt(targetPondIdx);
                wanted = float(std::atan2(-(tp.pos.y() - m.buddyPos.y()) / .62, tp.pos.x() - m.buddyPos.x()));
            } else if (hunt != Hunt::none || (chasing && err > 6.0)) {
                wanted = float(std::atan2(-dy / .62, dx));
            } else if (buddyPlay && yarnOn && dist > 1.0 && !movieActive) {
                wanted = float(std::atan2(-dy / .62, dx));
            } else if (movieActive && err < 14.0 && smoothSpeed < 18.0) {
                wanted = -0.50f;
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
                bool coverHide = isBallStalk && stalkUseCover;
                double wiggleStart = std::max(.4, stalkDuration - 1.35);
                if (isBallStalk) {
                    if (coverHide && huntT < wiggleStart * .58) {
                        double perpX = -uy, perpY = ux;
                        double peek = sin(huntT * 1.9) * 10.0 * bk;
                        QPointF hidePt = clampSpot(stalkCoverSpot + QPointF(perpX * peek, perpY * peek));
                        m.buddyVel = (hidePt - m.buddyPos) * 4.0;
                        m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                        stalkStepPhase += float(dt) * .6f;
                        stalkCreepEnv += (.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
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
            } else if (hunt == Hunt::bound) {
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                double leapSpd = Player::boundLeapSpeed(boundPhase);
                QPointF desiredVel(ux * leapSpd, uy * leapSpd);
                m.buddyVel += (desiredVel - m.buddyVel) * (1 - std::exp(-16.0 * dt));
                m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                double spd = std::hypot(m.buddyVel.x(), m.buddyVel.y());
                double accel = (spd - smoothSpeed) / dt;
                smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
                if (m.stalkProp[1].active && m.stalkProp[1].kind == 5) {
                    m.stalkProp[1].aimFrom = m.buddyPos + QPointF(ux * 14.0 * bk, -18.0 * bk);
                    m.stalkProp[1].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                    m.stalkProp[1].pos = m.stalkProp[1].aimTo;
                    m.stalkProp[1].wiggle = 1.0;
                }
            } else if (hunt == Hunt::pounce && isBallStalk) {
                double remT = std::max(.08, pounceDuration - huntT);
                double pSpd = std::clamp((dist - targetGap * .25) / remT, 280.0, 660.0);
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                QPointF desiredVel(ux * pSpd, uy * pSpd);
                m.buddyVel += (desiredVel - m.buddyVel) * (1 - std::exp(-14.0 * dt));
                m.buddyPos = clampSpot(m.buddyPos + m.buddyVel * dt);
                double spd = std::hypot(m.buddyVel.x(), m.buddyVel.y());
                smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = clamp(float((spd - 400.0) / 500.0), -.5f, 1.0f);
                if (m.stalkProp[1].active && m.stalkProp[1].kind == 5) {
                    m.stalkProp[1].aimFrom = m.buddyPos + QPointF(ux * 14.0 * bk, -18.0 * bk);
                    m.stalkProp[1].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                    m.stalkProp[1].pos = m.stalkProp[1].aimTo;
                    m.stalkProp[1].wiggle = 1.0;
                }
            } else if (ballWrestling ||
                       (buddyPlay && yarnOn && ballAct == BallAct::pond && pondStage != PondStage::approach)) {
                if (ballWrestling)
                    m.buddyPos = clampSpot(m.buddyPos + (wrestleCatPos - m.buddyPos) * (1 - std::exp(-10.0 * dt)));
                m.buddyVel = {};
                smoothSpeed = 0;
                a.push = 0;
            } else if (chasing || err > 6.0 || smoothSpeed > 8.0) {
                bool rushing = buddyFollow && hunt == Hunt::pounce;
                bool roamingNow = buddyPlay && yarnOn && ballAct == BallAct::roam;
                double omega = pfActiveBuddy ? pfOmega
                                             : (rushing ? 12.0
                                                        : (dragging ? 13.0
                                                                    : (movieActive ? 5.6
                                                                                   : (deskMode ? 7.8
                                                                                               : (buddyFollow ? 7.0
                                                                                                              : (roamingNow ? 4.2 : (directSpot ? 4.8 : 7.2)))))));
                double vmax = pfActiveBuddy ? pfVmax
                                            : (rushing ? 1850.0
                                                       : (dragging ? 1500.0
                                                                   : (movieActive ? 620.0
                                                                                  : (deskMode ? 1150.0
                                                                                              : (buddyFollow ? (dist > 450.0 ? 1400.0 : 920.0)
                                                                                                             : (roamingNow ? 190.0 : (directSpot ? 240.0 : 680.0)))))));
                double amax = pfActiveBuddy ? 3800.0
                                            : (rushing ? 16000.0
                                                       : (dragging ? 9500.0
                                                                   : (movieActive ? 3200.0
                                                                                  : (deskMode ? 5800.0
                                                                                              : (buddyFollow ? 4400.0
                                                                                                             : (roamingNow ? 1000.0 : (directSpot ? 1400.0 : 4200.0)))))));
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
            } else {
                m.buddyVel *= std::exp(-16 * dt);
                if (std::hypot(m.buddyVel.x(), m.buddyVel.y()) < 4.0)
                    m.buddyVel = {};
                smoothSpeed += (std::hypot(m.buddyVel.x(), m.buddyVel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
                a.push = clamp(float(-smoothSpeed / 600.0), -1.0f, 0.0f);
            }

            // Gentle cat-to-cat separation so the cats never overlap into one blob
            if (!pfActiveBuddy && !ballWrestling && !movieActive && !(buddyPlay && yarnOn && ballAct == BallAct::pond)) {
                auto separateFrom = [&](QPointF other, double minSep) {
                    QPointF sep = m.buddyPos - other;
                    double sd = std::hypot(sep.x(), sep.y());
                    if (sd > .5 && sd < minSep)
                        m.buddyPos = clampSpot(m.buddyPos + sep / sd * ((minSep - sd) * .28));
                };
                if (m.catReady)
                    separateFrom(m.catPos, 58.0 * k);
                if (s.value("companion", true).toBool() && m.cat2Ready)
                    separateFrom(m.cat2Pos, 60.0 * bk);
            }
            if (!movieActive && !pondOnRim) {
                m.buddyPos = clampSpot(Player::avoidPonds(m, s, m.buddyPos, bk, viewW, viewH));
                if (m.stalkProp[1].active && m.stalkProp[1].kind == 4)
                    m.stalkProp[1].pos = m.buddyPos + QPointF(0, 6.0 * bk);
            }
        }

        double unit = smoothSpeed / bk;
        bool moving = !m.buddyAtDesk && (unit > 24.0 || (chasing && !ballWrestling));

        batCooldown = std::max(0.0, batCooldown - dt);
        bool pondActiveStage = !movieActive && buddyPlay && yarnOn && ballAct == BallAct::pond &&
                               m.pondAt(targetPondIdx).active;
        bool pondLocked = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::perch ||
                                              pondStage == PondStage::dismount);
        bool pondPerchedNow = pondActiveStage && pondStage == PondStage::perch;
        bool pondClimbingNow = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::dismount);
        if (pondPerchedNow) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            int nearIdx = 0;
            double bestD = 1e9;
            for (int fi = 0; fi < int(tp.fish.size()); ++fi) {
                QPointF fp = tp.pos + QPointF(tp.fish[fi].x, tp.fish[fi].y) * tp.scale;
                double d = std::hypot(fp.x() - m.buddyPos.x(), fp.y() - m.buddyPos.y());
                if (d < bestD) {
                    bestD = d;
                    nearIdx = fi;
                }
            }
            const auto &fish = tp.fish[nearIdx];
            QPointF fp = tp.pos + QPointF(fish.x, fish.y) * tp.scale;
            float toFish = float(std::atan2(-(fp.y() - m.buddyPos.y()) / .62, fp.x() - m.buddyPos.x()));
            float targetLook = clamp(wrapAngle(toFish - a.heading), -.45f, .45f);
            pondLookYaw += (targetLook - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
            if (pawShaking) {
                pawShakePhase += float(dt);
                if (pawShakePhase >= .38f) {
                    pawShaking = false;
                    pawShakePhase = 0.0f;
                    pondDabCooldown = randomRange(1.8, 3.4);
                }
            } else if (dipBurstLeft > 0) {
                dipPhase += float(dt / .44);
                if (dipPhase >= .45f && !dipSplashFired) {
                    dipSplashFired = true;
                    Pose dp = Player::makePondDipPose(a.pose, pondLookYaw, dipPhase, dipRight, 0.0f);
                    QPointF pawScr = Player::rigPointToScreen(V3(33.0f, dipRight ? -7.0f : 7.0f, -12.0f), dp,
                                                              a.heading, m.buddyPos, bk);
                    double safeS = std::max(.5, tp.scale);
                    double lx = std::clamp((pawScr.x() - tp.pos.x()) / safeS, -tp.rx * .85, tp.rx * .85);
                    double ly = std::clamp((pawScr.y() - tp.pos.y()) / safeS, -tp.ry * .85, tp.ry * .85);
                    tp.addRipple(lx, ly, t, 34.0, true);
                    out.pondSplash = true;
                }
                if (dipPhase >= 1.0f) {
                    dipBurstLeft--;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                    if (dipBurstLeft == 0) {
                        pawShaking = true;
                        pawShakePhase = 0.0f;
                    }
                }
            } else {
                pondDabCooldown -= dt;
                if (pondDabCooldown <= 0) {
                    dipBurstLeft = randomRange(0, 1) < .5 ? 2 : 3;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                }
            }
        } else {
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            pawShaking = false;
            pawShakePhase = 0.0f;
            pondLookYaw += (0.0f - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
        }
        bool pondPoseActive = pondLocked || (pondActiveStage && pondStage == PondStage::approach &&
                                             std::hypot(pondApproachPos.x() - m.buddyPos.x(),
                                                        pondApproachPos.y() - m.buddyPos.y()) < 26.0 &&
                                             smoothSpeed < 34.0);
        pondWeight += ((pondPoseActive ? 1.0f : 0.0f) - pondWeight) * float(1 - std::exp(-10.0 * dt));
        if (!movieActive && buddyPlay && yarnOn && !curBallGrabbed && !watchingMain && ballAct == BallAct::chase &&
            hunt != Hunt::stalk && hunt != Hunt::bound && dist < targetGap + 20.0 && curBallZ < 32.0 &&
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
                if (ballBatsInRow >= chaseBurstLimit) {
                    int friendPond = (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                         ? Player::findFriendPondIndex(m, 1)
                                         : -1;
                    if (friendPond >= 0 && ballSessionTimer >= 6.0 && randomRange(0, 1) < .65)
                        enterPond(friendPond);
                    else
                        enterRoam(5.0, 9.0);
                }
            }
        }

        float runThreshold = a.act == Act::run ? 175.0f : 235.0f;
        if (reactDizzy) {
            a.heading = cos(a.heading) <= 0 ? -2.75f : -.4f;
            wanted = a.heading;
            a.play(Act::fall, true);
        } else if (clickedLeft) {
            a.play(Act::leftPaw, true);
        } else if (clickedRight) {
            a.play(Act::rightPaw, true);
        } else if (clickedBoth) {
            a.play(Act::bothPaws, true);
        } else if (swattedYarn) {
            a.play(pawRight ? Act::rightPaw : Act::leftPaw, true);
        } else if (dragging) {
            a.play(Act::drag);
        } else if (buddyFollow && newVoice) {
            bool again = a.act == Act::meow;
            a.play(Act::meow, true);
            if (again)
                a.step(.13f);
        } else if (reactHappy) {
            a.play(Act::purr, true);
        } else if (Player::hasDuration(a.act) && !Player::isFinished(a) &&
                   !(moving && (a.act == Act::stretch || a.act == Act::wake) && dist > 110 * bk)) {
            // Let active one-shot move finish naturally
        } else if (reactRoll || activeRoll) {
            a.play(Act::roll);
        } else if (hunt == Hunt::stalk) {
            a.play(Act::idle);
        } else if (hunt == Hunt::bound || hunt == Hunt::pounce || rushTimer > 0) {
            a.play(Act::run);
        } else if (ballWrestling || pondLocked) {
            a.play(Act::idle);
        } else if (moving) {
            if (a.act == Act::sleep && a.t > 1.5f && dist < 110 * bk)
                a.play(Act::wake, true);
            else
                a.play(unit > runThreshold ? Act::run : Act::walk);
        } else if (m.buddyAtDesk ||
                   (movieActive && std::hypot(focus.x() - m.buddyPos.x(), focus.y() - m.buddyPos.y()) < 14.0 &&
                    smoothSpeed < 18.0) ||
                   (buddyPlay && yarnOn && (ballAct == BallAct::roam || ballAct == BallAct::pond) &&
                    smoothSpeed < 16.0)) {
            a.play(Act::sit);
        } else if (buddyFollow && a.act == Act::sleep && idleTime < .15) {
            a.play(Act::wake, true);
        } else if (buddyFollow && idleTime > sleepAfter) {
            a.play(Act::sleep);
        } else if (buddyFollow && (t - m.sit < 1.2 || idleTime > std::min(5.0, idleSetting * .55))) {
            if (idleTime > nextStretch && idleTime < sleepAfter - 2.0) {
                nextStretch = idleTime + randomRange(13, 21);
                a.play(Act::stretch, true);
            } else {
                a.play(Act::sit);
            }
        } else {
            a.play(Act::idle);
        }

        a.gait = a.act == Act::run ? clamp(float(unit / 120.0), 1.9f, 3.6f)
                                   : clamp(float(unit / 55.0), 1.1f, 2.6f);
        a.step(float(dt));
        m.buddyHeading = a.heading;

        stalkWeight += ((hunt == Hunt::stalk ? 1.0f : 0.0f) - stalkWeight) *
                       float(1 - std::exp(-(hunt == Hunt::stalk ? 16.0 : 14.0) * dt));
        boundWeight += ((hunt == Hunt::bound ? 1.0f : 0.0f) - boundWeight) *
                       float(1 - std::exp(-(hunt == Hunt::bound ? 18.0 : 12.0) * dt));
        pounceWeight += ((hunt == Hunt::pounce ? 1.0f : 0.0f) - pounceWeight) *
                        float(1 - std::exp(-(hunt == Hunt::pounce ? 20.0 : 12.0) * dt));
        typeWeight += ((deskActiveTyping ? 1.0f : 0.0f) - typeWeight) *
                      float(1 - std::exp(-(deskActiveTyping ? 18.0 : 11.0) * dt));
        typePulse = m.typedAt >= 0 ? float(std::exp(-std::max(0.0, t - m.typedAt) * 16.0)) : 0.0f;
        wrestleWeight += ((ballWrestling ? 1.0f : 0.0f) - wrestleWeight) *
                         float(1 - std::exp(-(ballWrestling ? 7.5 : 8.5) * dt));
        bool pfBuddyNow = Player::isCatInPlayFight(m.playFight, 1);
        playFightWeight += ((pfBuddyNow ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfBuddyNow ? 10.0 : 9.0) * dt));
        double seatErr = std::hypot(focus.x() - m.buddyPos.x(), focus.y() - m.buddyPos.y());
        bool movieSeated = movieActive && seatErr < 16.0 && smoothSpeed < 20.0;
        bool pfCompNow = Player::isCatInPlayFight(m.playFight, 2);
        playFightWeight += ((pfCompNow ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfCompNow ? 10.0 : 9.0) * dt));
        movieWeight += ((movieSeated ? 1.0f : 0.0f) - movieWeight) *
                       float(1 - std::exp(-(movieSeated ? 6.0 : 9.0) * dt));

        if (ballWrestling) {
            Pose bp = Player::makeBellyPose(a.pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            out.holdBall = true;
            out.holdBallIdx = targetBallIdx;
            out.ballWrestling = true;
            out.holdBallPos = Player::rigPointToScreen(V3(5.0f, 0.0f, 4.0f), bp, a.heading, m.buddyPos, bk);
        }

        // Subtle non-disruptive hover ear-flick & glance for Cat #2.
        QPointF buddyTorso = m.buddyPos + QPointF(0, -18.0 * bk);
        double dBuddyCenter = std::hypot(m.pos.x() - buddyTorso.x(), m.pos.y() - buddyTorso.y());
        float buddyTargetGlance = 0.0f;
        if (movieActive || buddyFollow) {
            earFlickAt = -10;
        } else if (!m.held && !m.draggingDesk && !ballWrestling && !deskActiveTyping && hunt != Hunt::bound &&
                   hunt != Hunt::pounce && rushTimer <= 0 && dBuddyCenter < 78.0 * bk) {
            float toMouse = float(std::atan2(-(m.pos.y() - m.buddyPos.y()) / .62, m.pos.x() - m.buddyPos.x()));
            buddyTargetGlance = clamp(wrapAngle(toMouse - a.heading), -.22f, .22f);
            if (t >= subtleCooldown) {
                earFlickAt = t;
                subtleCooldown = t + randomRange(3.2, 5.5);
            }
        }
        float buddyTargetFallPitch = 0.0f;
        bool buddyFallActive = !movieActive && m.lastFallAt >= 0 && t - m.lastFallAt < .85;
        if (buddyFallActive && !ballWrestling && !deskActiveTyping && hunt != Hunt::bound && hunt != Hunt::pounce) {
            double dFall = std::hypot(m.lastFallPos.x() - m.buddyPos.x(), m.lastFallPos.y() - m.buddyPos.y());
            if (dFall < (m.buddyAtDesk ? 560.0 : 480.0)) {
                float toFall = float(std::atan2(-(m.lastFallPos.y() - m.buddyPos.y()) / .62,
                                                m.lastFallPos.x() - m.buddyPos.x()));
                if (!m.buddyAtDesk)
                    buddyTargetGlance = clamp(wrapAngle(toFall - a.heading), -.48f, .48f);
                double dyUp = m.buddyPos.y() - m.lastFallPos.y();
                buddyTargetFallPitch = dyUp > 20.0 ? clamp(float(dyUp / 600.0), .08f, .36f) : 0.0f;
                if (m.lastFallLanded && dFall < 340.0 && m.lastFallAt > seenFallLandAt) {
                    seenFallLandAt = m.lastFallAt;
                    fallStartleAt = t;
                    earFlickAt = t;
                }
            }
        }
        fallLookPitch += (buddyTargetFallPitch - fallLookPitch) * float(1 - std::exp(-9.0 * dt));
        subtleGlanceYaw += (buddyTargetGlance - subtleGlanceYaw) * float(1 - std::exp(-7.0 * dt));
        bool buddyEarFlick = !movieActive && earFlickAt >= 0 && t - earFlickAt < .38;
        bool buddyFallStartle = !movieActive && fallStartleAt >= 0 && t - fallStartleAt < .48;

        out.stalking = hunt == Hunt::stalk;
        out.bounding = hunt == Hunt::bound;
        out.pouncing = hunt == Hunt::pounce;
        out.roaming = buddyPlay && yarnOn && ballAct == BallAct::roam;
        out.atPond = buddyPlay && yarnOn && ballAct == BallAct::pond;
        out.pondClimbing = pondClimbingNow;
        out.pondPerched = pondPerchedNow;
        out.watchingMovie = movieActive;
        out.followingMouse = buddyFollow;
        out.asleep = buddyFollow && a.act == Act::sleep && a.t > 1.0f && !moving && hunt == Hunt::none &&
                     !m.held && smoothSpeed < 8.0 && !buddyFallStartle;
        bool questionActive = !movieActive && m.questionAt >= 0 && t - m.questionAt < 1.5;
        bool exclaimActive = !movieActive && m.exclaimAt >= 0 && t - m.exclaimAt < 1.1;
        bool bannerActive = m.buddyBannerAt >= 0 && t - m.buddyBannerAt < 1.6;
        bool resizeActive = m.buddyResizeAt >= 0 && t - m.buddyResizeAt < 1.2;
        if (movieActive) {
            out.active = moving || seatErr > 10.0 || std::hypot(m.buddyVel.x(), m.buddyVel.y()) > 4.0 ||
                         movieWeight < .98f || m.stalkProp[1].active;
        } else if (buddyFollow) {
            out.active = !out.asleep &&
                         (moving || hunt != Hunt::none || dragging || bannerActive || resizeActive ||
                          questionActive || exclaimActive || fallLookPitch > .01f || buddyFallStartle ||
                          (Player::hasDuration(a.act) && !Player::isFinished(a)) ||
                          std::hypot(m.buddyVel.x(), m.buddyVel.y()) > 2.0 || idleTime < .25);
        } else {
            out.active = buddyPlay || moving || deskActiveTyping || spectating || hunt != Hunt::none || rushTimer > 0 ||
                         ballWrestling || wrestleWeight > .02f || boundWeight > .02f || typeWeight > .02f ||
                         m.draggingDesk || resizeActive || buddyEarFlick || fallLookPitch > .01f || buddyFallStartle ||
                         m.stalkProp[1].active ||
                         questionActive || exclaimActive || bannerActive ||
                         (!deskActiveTyping && (t - m.last < 1.2 || abs(wrapAngle(wanted - a.heading)) > .02f)) ||
                         std::hypot(m.buddyVel.x(), m.buddyVel.y()) > 2.0;
        }
        return out;
    }

    RigFrame buildLive(const Style &style, const Motion &m) {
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
        if (boundWeight > .01f) {
            pose = Player::mixPose(pose, Player::makeBoundPose(pose, boundPhase), boundWeight);
        }
        if (pounceWeight > .01f) {
            float p = clamp01(float(huntT / max(.1, pounceDuration)));
            float arc = sin(PI * p);
            float pawZ = 5.0f + 11.0f * arc;
            Pose pp = pose;
            pp.hip = V3(-20.0f, 0.0f, 27.0f + arc * 6.0f);
            pp.chest = V3(15.0f, 0.0f, 31.0f + arc * 7.0f);
            pp.head = V3(30.0f, 0.0f, 45.0f + arc * 4.0f);
            pp.fl = V3(28.0f + 3.0f * arc, 6.2f, pawZ);
            pp.fr = V3(28.0f + 3.0f * arc, -6.2f, pawZ);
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
        if (abs(spectateYaw) > .005f || abs(spectatePitch) > .005f || abs(spectateRoll) > .005f) {
            pose.headYaw += spectateYaw;
            pose.headPitch += spectatePitch;
            pose.headRoll += spectateRoll;
            pose.earBack = clamp(pose.earBack - .10f, -.15f, 1.0f);
        }
        if (movieWeight < .2f && hunt == Hunt::none && !ballWrestling) {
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
        if (playFightWeight > .01f) {
            EyeMode em = a.eyes();
            Player::applyPlayFightPose(m, 1, nowT, pose, playFightWeight, em);
            return Rig::Build(pose, style, a.heading, em, -1, a.time);
        } else if (wrestleWeight > .01f) {
            Pose bp = Player::makeBellyPose(pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            pose = Player::mixPose(pose, bp, wrestleWeight);
        } else if (pondWeight > .01f && hunt == Hunt::none) {
            Pose dp = pose;
            if (ballAct == BallAct::pond && pondStage == PondStage::climb)
                dp = Player::makePondClimbPose(pose, float(std::clamp(pondStageT / .62, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::dismount)
                dp = Player::makePondDismountPose(pose, float(std::clamp(pondStageT / .42, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::approach)
                dp = Player::makePondPeerPose(pose, float(nowT));
            else
                dp = Player::makePondDipPose(pose, pondLookYaw, dipBurstLeft > 0 ? dipPhase : 0.0f, dipRight,
                                             pawShaking ? pawShakePhase : 0.0f);
            pose = Player::mixPose(pose, dp, pondWeight);
        } else if (movieWeight > .01f && wrestleWeight <= .01f) {
            Pose mp = pose;
            mp.headPitch = .28f + .04f * sin(float(nowT) * .41f + 1.1f);
            double gc = std::fmod(nowT, 11.0);
            float glanceW = gc > 9.3 ? smooth(float((gc - 9.3) / .25)) * (1.0f - smooth(float((gc - 10.75) / .25))) : 0.0f;
            float movieYaw = .16f + .14f * sin(float(nowT) * .48f + 1.2f);
            mp.headYaw = movieYaw + (-0.35f - movieYaw) * glanceW;
            mp.headRoll = .06f * sin(float(nowT) * .33f) - .14f * glanceW;
            mp.tailSide = .58f + .20f * sin(float(nowT) * 1.05f + 2.0f);
            mp.tailUp = .18f;
            mp.tailWave = .12f;
            pose = Player::mixPose(pose, mp, movieWeight);
        }
        if (movieWeight < .2f && abs(subtleGlanceYaw) > .005f && !ballWrestling) {
            pose.headYaw += subtleGlanceYaw * (stalkWeight > .2f ? .35f : .85f);
        }
        if (movieWeight < .2f && fallLookPitch > .005f && !ballWrestling) {
            pose.headPitch += fallLookPitch;
        }
        if (movieWeight < .2f && fallStartleAt >= 0 && nowT - fallStartleAt < .45 && !ballWrestling) {
            float arc = sin(PI * clamp01(float((nowT - fallStartleAt) / .30)));
            pose.head.z += 2.6f * arc;
            pose.earBack = clamp(pose.earBack - .22f * arc, -.15f, 1.0f);
        }
        if (movieWeight < .2f && earFlickAt >= 0 && nowT - earFlickAt < .38 && !ballWrestling) {
            float u = float((nowT - earFlickAt) / .38);
            float ef = sin(PI * u) * (.65f + .35f * sin(u * 3.0f * PI));
            pose.earBack = clamp(pose.earBack + .32f * ef, -.15f, 1.0f);
            pose.headRoll += .06f * ef;
            pose.tailSide += .14f * ef;
        }
        return Rig::Build(pose, style, a.heading, a.eyes(), -1, a.time);
    }
};
thread_local BuddyPlayer liveBuddy;

/** @brief Companion cat (default-on third cat): follows the mouse right away or free-roams with balls & pond. */
struct CompanionPlayer {
    using Hunt = Player::Hunt;
    using BallAct = Player::BallAct;
    using PondStage = Player::PondStage;
    Animator a{};
    double previous = -1, nowT = 0;
    Hunt hunt = Hunt::none;
    BallAct ballAct = BallAct::chase;
    double huntT = 0, stalkDuration = .54, pounceDuration = .24, huntCooldown = 0;
    double ballActT = 0, ballActDur = 0, batCooldown = 0;
    double wanderUntil = -1, nextStretch = 12;
    double questionAt = -10, exclaimAt = -10;
    double earFlickAt = -10, subtleCooldown = 0;
    float subtleGlanceYaw = 0.0f;
    float fallLookPitch = 0.0f;
    double fallStartleAt = -10, seenFallLandAt = -10;
    float stalkWeight = 0, boundWeight = 0, pounceWeight = 0, wrestleWeight = 0, movieWeight = 0, playFightWeight = 0;
    float boundPhase = 0;
    float kickEnv = 0, kickPhase = 0, pauseLook = 0, biteChomp = 0, wrestleSide = 1.0f;
    float wanted = -0.8f;
    double smoothSpeed = 0;
    int ballBatsInRow = 0;
    int targetBallIdx = 0;
    int chaseBurstLimit = 2;
    int lastPropKind = 0;
    double chaseTimer = 0, rushTimer = 0, pondDabCooldown = 0;
    double ballSessionTimer = 0, ballSessionDur = 30.0;
    float pondWeight = 0, pondLookYaw = 0, dipPhase = 0;
    int dipBurstLeft = 0;
    bool dipRight = false, dipSplashFired = false, hasLastPond = false;
    PondStage pondStage = PondStage::approach;
    int targetPondIdx = 0;
    int targetPondSlot = 0;
    double pondStageT = 0, lastPondScale = 1.0, pondRestCooldown = 0;
    float pawShakePhase = 0.0f;
    bool pawShaking = false;
    QPointF pondApproachPos{}, climbFrom{}, climbTo{};
    double seenThrowAt[2] = {-10, -10};
    bool isBallStalk = false, fromRush = false;
    bool stalkUseCover = false;
    QPointF stalkCoverSpot{};
    float stalkStepPhase = 0, stalkCreepEnv = 0;
    QPointF roamTarget{}, pondPerch{}, lastPondPos{}, wanderTarget{}, wrestleCatPos{};
    bool chasing = false, pawRight = false, questionSide = false, hasWander = false, ballWrestling = false;
    QPointF lastMousePos{}, downAt{};
    bool hasMousePos = false, dragging = false;
    double cursorSpeed = 0, lastDist = 0;
    unsigned int seenClick = 0;
    double lastDizzy = -2, lastHappy = -2, lastVoice = -2, lastRoll = -2;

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
        nextStretch = 12;
        questionAt = -10;
        exclaimAt = -10;
        earFlickAt = -10;
        subtleCooldown = 0;
        subtleGlanceYaw = 0.0f;
        fallLookPitch = 0.0f;
        fallStartleAt = -10;
        seenFallLandAt = -10;
        stalkUseCover = false;
        stalkCoverSpot = {};
        stalkWeight = 0;
        boundWeight = 0;
        boundPhase = 0;
        pounceWeight = 0;
        pounceDuration = .24;
        wrestleWeight = 0;
        movieWeight = 0;
        kickEnv = 0;
        kickPhase = 0;
        pauseLook = 0;
        biteChomp = 0;
        smoothSpeed = 0;
        ballBatsInRow = 0;
        targetBallIdx = 0;
        chaseBurstLimit = 2;
        lastPropKind = 0;
        chaseTimer = 0;
        rushTimer = 0;
        pondDabCooldown = 0;
        ballSessionTimer = 0;
        ballSessionDur = 30.0;
        pondWeight = 0;
        pondLookYaw = 0;
        dipPhase = 0;
        dipBurstLeft = 0;
        dipRight = false;
        dipSplashFired = false;
        hasLastPond = false;
        lastPondPos = {};
        pondStage = PondStage::approach;
        targetPondIdx = 0;
        targetPondSlot = 0;
        pondStageT = 0;
        lastPondScale = 1.0;
        pondRestCooldown = 0;
        pawShakePhase = 0.0f;
        pawShaking = false;
        pondApproachPos = {};
        climbFrom = {};
        climbTo = {};
        seenThrowAt[0] = -10;
        seenThrowAt[1] = -10;
        isBallStalk = false;
        fromRush = false;
        stalkStepPhase = 0;
        stalkCreepEnv = 0;
        roamTarget = {};
        pondPerch = {};
        wanderTarget = {};
        wrestleCatPos = {};
        chasing = false;
        hasWander = false;
        ballWrestling = false;
        lastMousePos = {};
        downAt = {};
        hasMousePos = false;
        dragging = false;
        cursorSpeed = 0;
        lastDist = 0;
        seenClick = 0;
        lastDizzy = -2;
        lastHappy = -2;
        lastVoice = -2;
        lastRoll = -2;
    }

    BuddyStep step(Motion &m, const QVariantMap &s, double t, QSize viewport, int mainWrestleBallIdx,
                   int buddyWrestleBallIdx) {
        BuddyStep out;
        if (!m.ready)
            return out;
        double dt = previous < 0 ? 1.0 / 60.0 : clamp(t - previous, .001, .05);
        previous = t;
        nowT = t;

        double k = std::clamp(s.value("companionSize", s.value("size", 64.0)).toDouble(), 24.0, 140.0) / 64.0;
        double gap = std::max(0.0, s.value("distance").toDouble()) * k;
        double pawReach = 33.0 * .64 * k;
        bool yarnOn = s.value("yarn").toBool();
        bool freeRoamCfg = s.value("companionFreeRoam", false).toBool();
        bool movieActive = s.value("movieMode").toBool() || m.fullscreenActive;
        bool followMode = !movieActive && !freeRoamCfg;
        bool roamMode = !movieActive && freeRoamCfg;
        double viewW = std::max(260.0, double(viewport.width()));
        double viewH = std::max(220.0, double(viewport.height()));
        double marginX = 46 * k, marginTop = 64 * k, marginBottom = 30 * k;
        auto clampSpot = [&](QPointF q) {
            return QPointF(std::clamp(q.x(), marginX, viewW - marginX),
                           std::clamp(q.y(), marginTop, viewH - marginBottom));
        };

        if (!m.cat2Ready) {
            m.cat2Pos = clampSpot(m.pos + QPointF(-(gap + 44.0), 26.0));
            m.cat2Vel = {};
            m.cat2Ready = true;
            wanted = -0.8f;
            a.heading = -0.8f;
            m.cat2Heading = -0.8;
            a.seek(float(t));
            lastMousePos = m.pos;
            hasMousePos = true;
            cursorSpeed = 0;
            lastDist = std::hypot(m.pos.x() - m.cat2Pos.x(), m.pos.y() - m.cat2Pos.y());
            seenClick = m.clickSeq;
            lastDizzy = m.dizzy;
            lastHappy = m.happy;
            lastVoice = m.voice;
            lastRoll = m.roll;
            nextStretch = 12 + randomRange(0, 5);
        }

        double rawJump = hasMousePos ? std::hypot(m.pos.x() - lastMousePos.x(), m.pos.y() - lastMousePos.y())
                                     : 0.0;
        double instCursorSpd = rawJump / dt;
        cursorSpeed += (instCursorSpd - cursorSpeed) * (1 - std::exp(-18.0 * dt));
        if (instCursorSpd > cursorSpeed)
            cursorSpeed = instCursorSpd;
        lastMousePos = m.pos;
        hasMousePos = true;

        questionAt = m.questionAt;
        exclaimAt = m.exclaimAt;
        questionSide = m.questionSide;

        bool clickedLeft = false, clickedRight = false, clickedBoth = false;
        if (m.clickSeq != seenClick) {
            seenClick = m.clickSeq;
            if (followMode) {
                if (m.clickButton == 0) {
                    clickedLeft = true;
                    downAt = m.pos;
                } else if (m.clickButton == 1) {
                    clickedRight = true;
                } else {
                    clickedBoth = true;
                }
            }
        }
        if (!followMode || !m.leftDown) {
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
        bool reactDizzy = followMode && newDizzy;
        bool reactHappy = followMode && newHappy;
        bool reactRoll = followMode && newRoll;
        bool activeRoll = followMode && (t - m.roll < .32 && a.act == Act::roll);
        double idleTime = std::max(0.0, t - std::max({m.last, m.tap, m.roll, m.voice}));
        double idleSetting = std::max(2.0, s.value("idle", 6.0).toDouble());
        double sleepAfter = yarnOn ? std::max(idleSetting, 45.0) : idleSetting;

        int nBalls = m.activeBalls();
        targetBallIdx = std::clamp(targetBallIdx, 0, nBalls - 1);
        auto isWrestled = [&](int idx) {
            return idx >= 0 && (idx == mainWrestleBallIdx || idx == buddyWrestleBallIdx);
        };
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
        auto pickTargetBall = [&](int avoidA, int avoidB, int preferDifferentFrom) {
            std::vector<int> farBalls, freeBalls;
            for (int i = 0; i < nBalls; ++i) {
                if (m.ballGrabbed(i) || i == avoidA || i == avoidB)
                    continue;
                freeBalls.push_back(i);
                QPointF bp = m.ballPos(i);
                if (std::hypot(bp.x() - m.cat2Pos.x(), bp.y() - m.cat2Pos.y()) >= 260.0)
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
            Player::releasePondSlot(m, 2);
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
            Player::dismissStalkProp(m.stalkProp[2], t);
        };
        auto enterPond = [&](int preferredPond = -1) {
            int picked = -1;
            if (s.value("pondEnabled", true).toBool()) {
                if (preferredPond >= 0 && preferredPond < Motion::kMaxPonds && m.pondAt(preferredPond).active)
                    picked = preferredPond;
                else
                    picked = Player::pickActivePondIndex(m);
            }
            if (picked < 0) {
                enterRoam(4.0, 7.0);
                return;
            }
            targetPondIdx = picked;
            targetPondSlot = Player::claimPondSlot(m, 2, targetPondIdx, m.cat2Pos);
            KoiPond &tp = m.pondAt(targetPondIdx);
            tp.fadeOutAt = -10;
            tp.lastVisitorAt = t;
            pondApproachPos = clampSpot(Player::pickPondApproach(tp, targetPondSlot, k));
            pondPerch = clampSpot(Player::pickPondPerch(tp, targetPondSlot, k));
            pondStage = PondStage::approach;
            pondStageT = 0;
            pawShaking = false;
            pawShakePhase = 0;
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
            ballAct = BallAct::pond;
            ballActT = 0;
            ballActDur = randomRange(25.0, 35.0);
            pondDabCooldown = randomRange(0.8, 1.5);
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hunt = Hunt::none;
            huntT = 0;
            Player::dismissStalkProp(m.stalkProp[2], t);
        };
        if (ballAct == BallAct::pond && m.pondAt(targetPondIdx).active) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            if (hasLastPond && (tp.pos != lastPondPos || tp.scale != lastPondScale)) {
                QPointF dPond = tp.pos - lastPondPos;
                pondApproachPos = clampSpot(Player::pickPondApproach(tp, targetPondSlot, k));
                pondPerch = clampSpot(Player::pickPondPerch(tp, targetPondSlot, k));
                if (pondStage == PondStage::perch)
                    m.cat2Pos = pondPerch;
                else if (pondStage == PondStage::climb || pondStage == PondStage::dismount) {
                    climbFrom = clampSpot(climbFrom + dPond);
                    climbTo = pondStage == PondStage::climb ? pondPerch : pondApproachPos;
                }
            }
            lastPondPos = tp.pos;
            lastPondScale = tp.scale;
            hasLastPond = true;
        } else {
            Player::releasePondSlot(m, 2);
            if (m.pond.active) {
                lastPondPos = m.pond.pos;
                lastPondScale = m.pond.scale;
                hasLastPond = true;
            }
        }
        if (roamMode && yarnOn && ballAct != BallAct::pond)
            ballSessionTimer += dt;
        Player::tickStalkProp(m.stalkProp[2], t);
        if (!roamMode || !yarnOn)
            Player::dismissStalkProp(m.stalkProp[2], t);

        bool justSawThrow = false;
        for (int i = 0; i < nBalls; ++i) {
            double ta = m.ballThrownTime(i);
            if (ta >= 0 && ta > seenThrowAt[i]) {
                seenThrowAt[i] = ta;
                if (roamMode && yarnOn && t - ta < .85 && ballAct != BallAct::wrestle && !isWrestled(i)) {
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

        bool watchingOther = false;
        if (roamMode && yarnOn && ballAct != BallAct::wrestle && isWrestled(targetBallIdx)) {
            int other = (nBalls > 1) ? (1 - targetBallIdx) : -1;
            if (other >= 0 && !m.ballGrabbed(other) && !isWrestled(other))
                targetBallIdx = other;
            else
                watchingOther = true;
        }
        if (m.demoTargetBall[2] >= 0 && m.demoTargetBall[2] < nBalls)
            targetBallIdx = m.demoTargetBall[2];
        QPointF curBall = m.ballPos(targetBallIdx);
        QPointF curBallVel = m.ballVel(targetBallIdx);
        double curBallZ = m.ballHeight(targetBallIdx);
        bool curBallGrabbed = m.ballGrabbed(targetBallIdx);
        double ballSpd = std::hypot(curBallVel.x(), curBallVel.y());

        QPointF focus = m.pos;
        double targetGap = gap;
        bool directSpot = false;
        bool wantBallStalk = justSawThrow;

        if (movieActive) {
            hunt = Hunt::none;
            huntT = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            ballWrestling = false;
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            hasWander = false;
            Player::dismissStalkProp(m.stalkProp[2], t);
            bool buddyOn = s.value("buddy", true).toBool();
            double bk = std::max(.3, (s.contains("buddySize") ? s.value("buddySize").toDouble()
                                                               : s.value("size").toDouble() * .88) / 64.0);
            double unitS = buddyOn ? std::max(k, bk) : k;
            double seat1X = std::clamp(64.0 * k, 46.0 * k, viewW - 46.0 * k);
            focus = clampSpot(QPointF(seat1X + 60.0 * unitS, viewH - marginBottom - 3.0 * k));
            targetGap = 0;
            directSpot = true;
        } else if (followMode) {
            ballAct = BallAct::chase;
            ballActT = 0;
            ballBatsInRow = 0;
            chaseTimer = 0;
            rushTimer = 0;
            fromRush = false;
            isBallStalk = false;
            hasWander = false;
            bool mainFollows = !s.value("freeRoam").toBool();
            focus = m.pos;
            targetGap = gap + (mainFollows ? 16.0 * k : 0.0);
            directSpot = false;
        } else if (yarnOn) {
            if (curBallGrabbed) {
                if (nBalls > 1 && !m.ballGrabbed(1 - targetBallIdx) && !isWrestled(1 - targetBallIdx) &&
                    ballAct == BallAct::chase) {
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
                    targetGap = std::max(100.0, 110.0 * k);
                    directSpot = false;
                }
            }
            if (roamMode && !curBallGrabbed && ballAct != BallAct::pond && m.demoForcePond[2] &&
                s.value("pondEnabled", true).toBool() && Player::pickActivePondIndex(m) >= 0) {
                enterPond(0);
            }
            if (!curBallGrabbed && watchingOther) {
                focus = clampSpot(m.catReady ? m.catPos : m.buddyPos);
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
                if (!s.value("pondEnabled", true).toBool() || !m.pondAt(targetPondIdx).active) {
                    ballSessionTimer = 0;
                    ballSessionDur = randomRange(25.0, 35.0);
                    pondStage = PondStage::approach;
                    pawShaking = false;
                    enterRoam(3.5, 6.0);
                    focus = roamTarget;
                    targetGap = 0;
                    directSpot = true;
                } else {
                    KoiPond &tp = m.pondAt(targetPondIdx);
                    tp.lastVisitorAt = t;
                    tp.fadeOutAt = -10;
                    directSpot = true;
                    targetGap = 0;
                    if (pondStage == PondStage::approach) {
                        focus = pondApproachPos;
                        if (std::hypot(pondApproachPos.x() - m.cat2Pos.x(),
                                       pondApproachPos.y() - m.cat2Pos.y()) < 26.0 &&
                            smoothSpeed < 34.0) {
                            pondStageT += dt;
                            if (pondStageT >= .38) {
                                climbFrom = m.cat2Pos;
                                climbTo = pondPerch;
                                pondStage = PondStage::climb;
                                pondStageT = 0;
                            }
                        } else {
                            pondStageT = 0;
                        }
                    } else if (pondStage == PondStage::climb) {
                        focus = pondPerch;
                        pondStageT += dt;
                        double p = std::clamp(pondStageT / .62, 0.0, 1.0);
                        m.cat2Pos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                        m.cat2Vel = {};
                        smoothSpeed = 0;
                        if (p >= 1.0) {
                            pondStage = PondStage::perch;
                            pondStageT = 0;
                            ballActT = 0;
                            pondDabCooldown = randomRange(.7, 1.4);
                        }
                    } else if (pondStage == PondStage::perch) {
                        focus = pondPerch;
                        m.cat2Pos = pondPerch;
                        m.cat2Vel = {};
                        smoothSpeed = 0;
                        ballActT += dt;
                        if (ballActT >= ballActDur) {
                            climbFrom = m.cat2Pos;
                            climbTo = pondApproachPos;
                            pondStage = PondStage::dismount;
                            pondStageT = 0;
                            dipBurstLeft = 0;
                            pawShaking = false;
                        }
                    } else {
                        focus = pondApproachPos;
                        pondStageT += dt;
                        double p = std::clamp(pondStageT / .42, 0.0, 1.0);
                        m.cat2Pos = clampSpot(climbFrom + (climbTo - climbFrom) * smooth(float(p)));
                        m.cat2Vel = {};
                        smoothSpeed = 0;
                        if (p >= 1.0) {
                            pondStage = PondStage::approach;
                            Player::releasePondSlot(m, 2);
                            pondRestCooldown = t + 16.0;
                            ballSessionTimer = 0;
                            ballSessionDur = randomRange(25.0, 35.0);
                            enterRoam(4.0, 6.5);
                            focus = roamTarget;
                        }
                    }
                }
            } else if (!curBallGrabbed && ballAct == BallAct::roam) {
                focus = roamTarget;
                targetGap = 0;
                directSpot = true;
                ballActT += dt;
                if (ballActT >= ballActDur) {
                    int friendPond = (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                         ? Player::findFriendPondIndex(m, 2)
                                         : -1;
                    if (friendPond >= 0 && ballSessionTimer >= 4.0 && randomRange(0, 1) < .80) {
                        enterPond(friendPond);
                        focus = pondApproachPos;
                    } else if (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown &&
                               Player::pickActivePondIndex(m) >= 0 && ballSessionTimer >= ballSessionDur) {
                        enterPond(-1);
                        focus = pondApproachPos;
                    } else {
                        int nextIdx = pickTargetBall(mainWrestleBallIdx, buddyWrestleBallIdx, targetBallIdx);
                        QPointF nb = m.ballPos(nextIdx);
                        double nd = std::hypot(nb.x() - m.cat2Pos.x(), nb.y() - m.cat2Pos.y());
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

        double dx = focus.x() - m.cat2Pos.x();
        double dy = focus.y() - m.cat2Pos.y();
        double dist = std::hypot(dx, dy);
        double distJump = dist - lastDist;
        lastDist = dist;

        bool canBallStalk = roamMode && yarnOn && !curBallGrabbed && !watchingOther && !ballWrestling &&
                            ballAct == BallAct::chase;
        bool canPointerStalk = followMode && !m.held && !dragging && !reactDizzy && !newVoice && !reactRoll &&
                               a.act != Act::fall && a.act != Act::roll;
        bool canHunt = canBallStalk || canPointerStalk;
        if (rushTimer > 0) {
            if (!canBallStalk || dist < targetGap + 24.0) {
                rushTimer = 0;
                if (!canBallStalk) {
                    fromRush = false;
                    Player::dismissStalkProp(m.stalkProp[2], t);
                }
            } else {
                rushTimer = std::max(0.0, rushTimer - dt);
                if (rushTimer <= 0) {
                    fromRush = false;
                    Player::dismissStalkProp(m.stalkProp[2], t);
                }
            }
        }
        if (!canHunt) {
            if (hunt != Hunt::none) {
                hunt = Hunt::none;
                huntT = 0;
                isBallStalk = false;
                stalkUseCover = false;
            }
            if (!ballWrestling)
                Player::dismissStalkProp(m.stalkProp[2], t);
        } else if (hunt == Hunt::none) {
            bool ballTrigger = canBallStalk && dist >= (m.demoForceStalkKind[2] != 0 ? 220.0 : 260.0) &&
                               (wantBallStalk || m.demoForceStalkKind[2] != 0 || smoothSpeed < 220.0);
            bool farEnough = dist > std::max(480.0, targetGap + 420.0);
            bool sharpFlick = cursorSpeed > 2200.0 || distJump > 260.0;
            bool calmOrReverse = smoothSpeed < 220.0 || (m.cat2Vel.x() * dx + m.cat2Vel.y() * dy) < -50.0 * dist;
            bool ptrTrigger = canPointerStalk && farEnough && sharpFlick && calmOrReverse;
            if (t >= huntCooldown && (ballTrigger || ptrTrigger)) {
                hunt = Hunt::stalk;
                huntT = 0;
                isBallStalk = ballTrigger;
                stalkDuration = isBallStalk ? (m.demoStalkDur > 0.0 ? m.demoStalkDur : randomRange(5.0, 9.5))
                                            : (dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58));
                stalkStepPhase = 0;
                stalkCreepEnv = 0;
                stalkUseCover = false;
                rushTimer = 0;
                fromRush = false;
                m.cat2Vel *= isBallStalk ? .20 : .25;
                chasing = true;
                if (isBallStalk)
                    Player::beginStalk(m.stalkProp[2], lastPropKind, stalkUseCover, stalkCoverSpot, m, s,
                                       m.cat2Pos, curBall, k, t, viewW, viewH, m.demoForceStalkKind[2]);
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
            } else if (dist < targetGap + 85.0) {
                hunt = Hunt::none;
                huntT = 0;
                stalkUseCover = false;
                Player::dismissStalkProp(m.stalkProp[2], t);
            }
            if (hunt == Hunt::stalk && huntT >= stalkDuration) {
                stalkUseCover = false;
                if (m.stalkProp[2].active && m.stalkProp[2].kind == 4)
                    Player::dismissStalkProp(m.stalkProp[2], t);
                double pounceRange = std::max(175.0, targetGap + 145.0 * k);
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                if (isBallStalk) {
                    fromRush = true;
                    batCooldown = 0;
                    if (dist > pounceRange) {
                        hunt = Hunt::bound;
                        huntT = 0;
                        boundPhase = 0.0f;
                        rushTimer = 4.5;
                        m.cat2Vel = QPointF(ux * 360.0, uy * 360.0);
                    } else {
                        hunt = Hunt::pounce;
                        huntT = 0;
                        pounceDuration = .34;
                        huntCooldown = t + .15;
                        rushTimer = 1.2;
                        double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                        m.cat2Vel = QPointF(ux * pSpd, uy * pSpd);
                    }
                } else {
                    hunt = Hunt::pounce;
                    huntT = 0;
                    pounceDuration = .24;
                    huntCooldown = t + .15;
                    m.cat2Vel = QPointF(ux * 680.0, uy * 680.0);
                }
            }
        } else if (hunt == Hunt::bound) {
            double pounceRange = std::max(175.0, targetGap + 145.0 * k);
            huntT += dt;
            boundPhase += float(dt / .31);
            if (boundPhase >= 1.0f)
                boundPhase -= 1.0f;
            bool atFootplant = boundPhase <= .22f || boundPhase >= .78f;
            if ((dist <= pounceRange && atFootplant) || dist <= targetGap + 95.0) {
                hunt = Hunt::pounce;
                huntT = 0;
                pounceDuration = .34;
                huntCooldown = t + .15;
                rushTimer = 1.2;
                fromRush = true;
                batCooldown = 0;
                double ux = dx / std::max(dist, 1e-4);
                double uy = dy / std::max(dist, 1e-4);
                double pSpd = std::clamp((dist - targetGap * .35) / pounceDuration, 340.0, 660.0);
                m.cat2Vel = QPointF(ux * pSpd, uy * pSpd);
            } else if (huntT >= 4.2 || !roamMode || !yarnOn) {
                hunt = Hunt::none;
                huntCooldown = t + 1.2;
                isBallStalk = false;
                fromRush = false;
                rushTimer = 0;
                Player::dismissStalkProp(m.stalkProp[2], t);
            }
        } else if (hunt == Hunt::pounce) {
            huntT += dt;
            if (canPointerStalk && !isBallStalk && t >= huntCooldown &&
                dist > std::max(480.0, targetGap + 420.0) && distJump > 260.0) {
                hunt = Hunt::stalk;
                huntT = 0;
                stalkDuration = dist > 850.0 ? .42 : (dist > 550.0 ? .52 : .58);
                m.cat2Vel *= .25;
            } else if (huntT >= pounceDuration || dist < targetGap + 20.0) {
                hunt = Hunt::none;
                huntCooldown = t + (isBallStalk ? 1.4 : .12);
                isBallStalk = false;
            }
        }

        double startThresh = directSpot ? 12.0 : (followMode && m.leftDown ? 10.0 : targetGap + 12.0);
        double stopThresh = directSpot ? 4.0 : (followMode && m.leftDown ? 4.0 : targetGap + 4.0);
        if (hunt != Hunt::none || (!ballWrestling && dist > startThresh))
            chasing = true;
        else if (ballWrestling || (dist <= stopThresh && smoothSpeed < 22.0))
            chasing = false;

        bool pfActiveComp = Player::isCatInPlayFight(m.playFight, 2);
        QPointF goal = m.cat2Pos;
        double pfVmax = 0.0, pfOmega = 0.0;
        bool pfLockFace = false;
        float pfFaceHeading = wanted;
        if (pfActiveComp) {
            Player::computePlayFightSteer(m, 2, k, viewW, viewH, s, goal, pfVmax, pfOmega, pfLockFace,
                                          pfFaceHeading);
            goal = Player::steerAroundPonds(m, s, m.cat2Pos, goal, k, viewW, viewH);
        } else if (directSpot) {
            goal = focus;
        } else if (dist > targetGap + 2.0) {
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            goal = clampSpot(QPointF(focus.x() - ux * targetGap, focus.y() - uy * targetGap));
        }
        bool pondOnRim = roamMode && yarnOn && ballAct == BallAct::pond && pondStage != PondStage::approach;
        if (!pfActiveComp && !movieActive && !pondOnRim && !ballWrestling) {
            goal = Player::steerAroundPonds(m, s, m.cat2Pos, goal, k, viewW, viewH);
        }
        double ex = goal.x() - m.cat2Pos.x();
        double ey = goal.y() - m.cat2Pos.y();
        double err = std::hypot(ex, ey);
        if (pfActiveComp)
            chasing = err > 8.0;

        bool facePondNow = roamMode && yarnOn && ballAct == BallAct::pond && m.pondAt(targetPondIdx).active &&
                           (pondStage != PondStage::approach ||
                            std::hypot(pondApproachPos.x() - m.cat2Pos.x(),
                                       pondApproachPos.y() - m.cat2Pos.y()) < 26.0);
        if (pfActiveComp && pfLockFace) {
            wanted = pfFaceHeading;
        } else if (pfActiveComp && err > 8.0) {
            wanted = float(std::atan2(-ey / .62, ex));
        } else if (ballWrestling) {
            wanted = wrestleSide > 0 ? -2.96f : -.18f;
        } else if (facePondNow) {
            const KoiPond &tp = m.pondAt(targetPondIdx);
            wanted = float(std::atan2(-(tp.pos.y() - m.cat2Pos.y()) / .62, tp.pos.x() - m.cat2Pos.x()));
        } else if (hunt != Hunt::none || (chasing && err > 6.0)) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (roamMode && yarnOn && dist > 1.0) {
            wanted = float(std::atan2(-dy / .62, dx));
        } else if (movieActive && err < 14.0 && smoothSpeed < 18.0) {
            wanted = -0.42f;
        } else if (!m.held && idleTime > .35) {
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
            StalkProp &sp = m.stalkProp[2];
            bool coverHide = isBallStalk && stalkUseCover;
            double wiggleStart = std::max(.4, stalkDuration - 1.35);
            if (isBallStalk) {
                if (coverHide && huntT < wiggleStart * .58) {
                    double perpX = -uy, perpY = ux;
                    double peek = sin(huntT * 1.9) * 10.0 * k;
                    QPointF hidePt = clampSpot(stalkCoverSpot + QPointF(perpX * peek, perpY * peek));
                    m.cat2Vel = (hidePt - m.cat2Pos) * 4.0;
                    m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
                    stalkStepPhase += float(dt) * .6f;
                    stalkCreepEnv += (0.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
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
                    m.cat2Vel += (desiredVel - m.cat2Vel) * (1 - std::exp(-12.0 * dt));
                    m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
                    if (sp.active)
                        sp.wiggle = sp.kind == 5 ? std::clamp(huntT / std::max(.5, stalkDuration), 0.0, 1.0)
                                                 : (.18 * creepGate * sin(huntT * 8.0));
                } else {
                    creepSpeed = 0.0;
                    stalkCreepEnv += (0.0f - stalkCreepEnv) * float(1 - std::exp(-12.0 * dt));
                    QPointF desiredVel(0, 0);
                    m.cat2Vel += (desiredVel - m.cat2Vel) * (1 - std::exp(-12.0 * dt));
                    m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
                    float wr = smooth(float((huntT - wiggleStart) / .35));
                    if (sp.active)
                        sp.wiggle = sp.kind == 5 ? (0.85 + 0.15 * wr) : (wr * sin(huntT * 18.0));
                }
                if (sp.active && sp.kind == 4) {
                    sp.pos = m.cat2Pos + QPointF(0, 6.0 * k);
                    sp.creepLift = stalkCreepEnv;
                } else if (sp.active && sp.kind == 5) {
                    sp.aimFrom = m.cat2Pos + QPointF(ux * 14.0 * k, -18.0 * k);
                    sp.aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                    sp.pos = sp.aimTo;
                }
            } else {
                double creepFrac = huntT / std::max(.05, stalkDuration);
                creepSpeed = creepFrac < .32 ? 52.0 : 12.0;
                QPointF desiredVel(ux * creepSpeed, uy * creepSpeed);
                m.cat2Vel += (desiredVel - m.cat2Vel) * (1 - std::exp(-12.0 * dt));
                m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
            }
            smoothSpeed += (std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = 0;
        } else if (hunt == Hunt::bound) {
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            double leapSpd = Player::boundLeapSpeed(boundPhase);
            QPointF desiredVel(ux * leapSpd, uy * leapSpd);
            m.cat2Vel += (desiredVel - m.cat2Vel) * (1 - std::exp(-16.0 * dt));
            m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
            double spd = std::hypot(m.cat2Vel.x(), m.cat2Vel.y());
            double accel = (spd - smoothSpeed) / dt;
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
            if (m.stalkProp[2].active && m.stalkProp[2].kind == 5) {
                m.stalkProp[2].aimFrom = m.cat2Pos + QPointF(ux * 14.0 * k, -18.0 * k);
                m.stalkProp[2].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                m.stalkProp[2].pos = m.stalkProp[2].aimTo;
                m.stalkProp[2].wiggle = 1.0;
            }
        } else if (hunt == Hunt::pounce && isBallStalk) {
            double remT = std::max(.08, pounceDuration - huntT);
            double pSpd = std::clamp((dist - targetGap * .25) / remT, 280.0, 660.0);
            double ux = dx / std::max(dist, 1e-4);
            double uy = dy / std::max(dist, 1e-4);
            QPointF desiredVel(ux * pSpd, uy * pSpd);
            m.cat2Vel += (desiredVel - m.cat2Vel) * (1 - std::exp(-14.0 * dt));
            m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
            double spd = std::hypot(m.cat2Vel.x(), m.cat2Vel.y());
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float((spd - 400.0) / 500.0), -.5f, 1.0f);
            if (m.stalkProp[2].active && m.stalkProp[2].kind == 5) {
                m.stalkProp[2].aimFrom = m.cat2Pos + QPointF(ux * 14.0 * k, -18.0 * k);
                m.stalkProp[2].aimTo = QPointF(curBall.x(), curBall.y() - curBallZ * .9075);
                m.stalkProp[2].pos = m.stalkProp[2].aimTo;
                m.stalkProp[2].wiggle = 1.0;
            }
        } else if (ballWrestling ||
                   (roamMode && yarnOn && ballAct == BallAct::pond && pondStage != PondStage::approach)) {
            if (ballWrestling)
                m.cat2Pos = clampSpot(m.cat2Pos + (wrestleCatPos - m.cat2Pos) * (1 - std::exp(-10.0 * dt)));
            m.cat2Vel = {};
            smoothSpeed = 0;
            a.push = 0;
        } else if (chasing || err > 6.0 || smoothSpeed > 8.0) {
            bool rushing = followMode && hunt == Hunt::pounce;
            bool roamingNow = roamMode && yarnOn && ballAct == BallAct::roam;
            double omega = pfActiveComp ? pfOmega
                                        : (rushing ? 12.0
                                                   : (dragging ? 13.0
                                                               : (movieActive ? 5.6
                                                                              : (followMode ? 7.0
                                                                                            : (roamingNow ? 4.2 : (directSpot ? 4.8 : 7.2))))));
            double vmax = pfActiveComp ? pfVmax
                                       : (rushing ? 1850.0
                                                  : (dragging ? 1500.0
                                                              : (movieActive ? 580.0
                                                                             : (followMode ? (dist > 450.0 ? 1420.0 : 930.0)
                                                                                           : (roamingNow ? 190.0 : (directSpot ? 240.0 : 680.0))))));
            double amax = pfActiveComp ? 3800.0
                                       : (rushing ? 16000.0
                                                  : (dragging ? 9500.0
                                                              : (movieActive ? 3100.0
                                                                             : (followMode ? 4500.0
                                                                                           : (roamingNow ? 1000.0 : (directSpot ? 1400.0 : 4200.0))))));
            double ax = omega * omega * ex - 2.0 * omega * m.cat2Vel.x();
            double ay = omega * omega * ey - 2.0 * omega * m.cat2Vel.y();
            double am = std::hypot(ax, ay);
            if (am > amax) {
                ax *= amax / am;
                ay *= amax / am;
            }
            m.cat2Vel.rx() += ax * dt;
            m.cat2Vel.ry() += ay * dt;
            double spd = std::hypot(m.cat2Vel.x(), m.cat2Vel.y());
            if (spd > vmax) {
                m.cat2Vel *= vmax / spd;
                spd = vmax;
            }
            m.cat2Pos = clampSpot(m.cat2Pos + m.cat2Vel * dt);
            if (err < 2.5 && spd < 12.0) {
                m.cat2Vel = {};
                spd = 0;
            }
            double accel = (spd - smoothSpeed) / dt;
            smoothSpeed += (spd - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(accel / 2200.0), -1.0f, 1.0f);
        } else {
            m.cat2Vel *= std::exp(-16 * dt);
            if (std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) < 4.0)
                m.cat2Vel = {};
            smoothSpeed += (std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) - smoothSpeed) * (1 - std::exp(-12 * dt));
            a.push = clamp(float(-smoothSpeed / 600.0), -1.0f, 0.0f);
        }

        // Gentle separation from Cat #1 and any roaming/following Buddy so the three cats stay readable
        if (!pfActiveComp && !ballWrestling && !movieActive && !(roamMode && yarnOn && ballAct == BallAct::pond)) {
            auto separateFrom = [&](QPointF other, double minSep) {
                QPointF sep = m.cat2Pos - other;
                double sd = std::hypot(sep.x(), sep.y());
                if (sd > .5 && sd < minSep)
                    m.cat2Pos = clampSpot(m.cat2Pos + sep / sd * ((minSep - sd) * .28));
            };
            if (m.catReady)
                separateFrom(m.catPos, 62.0 * k);
            if (s.value("buddy", true).toBool() && m.buddyReady && !m.buddyAtDesk)
                separateFrom(m.buddyPos, 62.0 * k);
        }
        if (!movieActive && !pondOnRim) {
            m.cat2Pos = clampSpot(Player::avoidPonds(m, s, m.cat2Pos, k, viewW, viewH));
            if (m.stalkProp[2].active && m.stalkProp[2].kind == 4)
                m.stalkProp[2].pos = m.cat2Pos + QPointF(0, 6.0 * k);
        }

        double unit = smoothSpeed / k;
        bool moving = unit > 24.0 || (chasing && !ballWrestling);

        batCooldown = std::max(0.0, batCooldown - dt);
        bool pondActiveStage = roamMode && yarnOn && ballAct == BallAct::pond && m.pondAt(targetPondIdx).active;
        bool pondLocked = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::perch ||
                                              pondStage == PondStage::dismount);
        bool pondPerchedNow = pondActiveStage && pondStage == PondStage::perch;
        bool pondClimbingNow = pondActiveStage && (pondStage == PondStage::climb || pondStage == PondStage::dismount);
        if (pondPerchedNow) {
            KoiPond &tp = m.pondAt(targetPondIdx);
            int nearIdx = 0;
            double bestD = 1e9;
            for (int fi = 0; fi < int(tp.fish.size()); ++fi) {
                QPointF fp = tp.pos + QPointF(tp.fish[fi].x, tp.fish[fi].y) * tp.scale;
                double d = std::hypot(fp.x() - m.cat2Pos.x(), fp.y() - m.cat2Pos.y());
                if (d < bestD) {
                    bestD = d;
                    nearIdx = fi;
                }
            }
            const auto &fish = tp.fish[nearIdx];
            QPointF fp = tp.pos + QPointF(fish.x, fish.y) * tp.scale;
            float toFish = float(std::atan2(-(fp.y() - m.cat2Pos.y()) / .62, fp.x() - m.cat2Pos.x()));
            float targetLook = clamp(wrapAngle(toFish - a.heading), -.45f, .45f);
            pondLookYaw += (targetLook - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
            if (pawShaking) {
                pawShakePhase += float(dt);
                if (pawShakePhase >= .38f) {
                    pawShaking = false;
                    pawShakePhase = 0.0f;
                    pondDabCooldown = randomRange(1.8, 3.4);
                }
            } else if (dipBurstLeft > 0) {
                dipPhase += float(dt / .44);
                if (dipPhase >= .45f && !dipSplashFired) {
                    dipSplashFired = true;
                    Pose dp = Player::makePondDipPose(a.pose, pondLookYaw, dipPhase, dipRight, 0.0f);
                    QPointF pawScr = Player::rigPointToScreen(V3(33.0f, dipRight ? -7.0f : 7.0f, -12.0f), dp,
                                                              a.heading, m.cat2Pos, k);
                    double safeS = std::max(.5, tp.scale);
                    double lx = std::clamp((pawScr.x() - tp.pos.x()) / safeS, -tp.rx * .85, tp.rx * .85);
                    double ly = std::clamp((pawScr.y() - tp.pos.y()) / safeS, -tp.ry * .85, tp.ry * .85);
                    tp.addRipple(lx, ly, t, 34.0, true);
                    out.pondSplash = true;
                }
                if (dipPhase >= 1.0f) {
                    dipBurstLeft--;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                    if (dipBurstLeft == 0) {
                        pawShaking = true;
                        pawShakePhase = 0.0f;
                    }
                }
            } else {
                pondDabCooldown -= dt;
                if (pondDabCooldown <= 0) {
                    dipBurstLeft = randomRange(0, 1) < .5 ? 2 : 3;
                    dipPhase = 0;
                    dipSplashFired = false;
                    dipRight = !dipRight;
                }
            }
        } else {
            dipBurstLeft = 0;
            dipPhase = 0;
            dipSplashFired = false;
            pawShaking = false;
            pawShakePhase = 0.0f;
            pondLookYaw += (0.0f - pondLookYaw) * float(1 - std::exp(-8.0 * dt));
        }
        bool pondPoseActive = pondLocked || (pondActiveStage && pondStage == PondStage::approach &&
                                             std::hypot(pondApproachPos.x() - m.cat2Pos.x(),
                                                        pondApproachPos.y() - m.cat2Pos.y()) < 26.0 &&
                                             smoothSpeed < 34.0);
        pondWeight += ((pondPoseActive ? 1.0f : 0.0f) - pondWeight) * float(1 - std::exp(-10.0 * dt));
        if (roamMode && yarnOn && !curBallGrabbed && !watchingOther && ballAct == BallAct::chase &&
            hunt != Hunt::stalk && hunt != Hunt::bound && dist < targetGap + 20.0 && curBallZ < 32.0 &&
            (batCooldown <= 0 || fromRush)) {
            double r = randomRange(0.0, 1.0);
            bool hitFromRush = fromRush;
            fromRush = false;
            rushTimer = 0;
            Player::dismissStalkProp(m.stalkProp[2], t);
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
                QPointF pocketOff = Player::rigPointToScreen(V3(5.0f, 0.0f, 4.0f), sample, bh, QPointF(), k);
                wrestleCatPos = clampSpot(curBall - pocketOff);
                ballWrestling = true;
                chasing = false;
                hunt = Hunt::none;
            } else {
                swattedYarn = true;
                pawRight = !pawRight;
                QPointF targetPt = (m.catReady && randomRange(0, 1) < .35) ? m.catPos : (curBall + (curBall - m.cat2Pos));
                double bx = targetPt.x() - curBall.x();
                double by = targetPt.y() - curBall.y();
                if (std::hypot(bx, by) < 12.0) {
                    bx = curBall.x() - m.cat2Pos.x();
                    by = curBall.y() - m.cat2Pos.y();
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
                if (ballBatsInRow >= chaseBurstLimit) {
                    int friendPond = (s.value("pondEnabled", true).toBool() && t >= pondRestCooldown)
                                         ? Player::findFriendPondIndex(m, 2)
                                         : -1;
                    if (friendPond >= 0 && ballSessionTimer >= 6.0 && randomRange(0, 1) < .65)
                        enterPond(friendPond);
                    else
                        enterRoam(5.0, 9.0);
                }
            }
        }

        float runThreshold = a.act == Act::run ? 175.0f : 235.0f;
        if (reactDizzy) {
            a.heading = cos(a.heading) <= 0 ? -2.75f : -.4f;
            wanted = a.heading;
            a.play(Act::fall, true);
        } else if (clickedLeft) {
            a.play(Act::leftPaw, true);
        } else if (clickedRight) {
            a.play(Act::rightPaw, true);
        } else if (clickedBoth) {
            a.play(Act::bothPaws, true);
        } else if (swattedYarn) {
            a.play(pawRight ? Act::rightPaw : Act::leftPaw, true);
        } else if (dragging) {
            a.play(Act::drag);
        } else if (followMode && newVoice) {
            bool again = a.act == Act::meow;
            a.play(Act::meow, true);
            if (again)
                a.step(.13f);
        } else if (reactHappy) {
            a.play(Act::purr, true);
        } else if (Player::hasDuration(a.act) && !Player::isFinished(a) &&
                   !(moving && (a.act == Act::stretch || a.act == Act::wake) && dist > 110 * k)) {
            // Let active one-shot move finish naturally
        } else if (reactRoll || activeRoll) {
            a.play(Act::roll);
        } else if (hunt == Hunt::stalk) {
            a.play(Act::idle);
        } else if (hunt == Hunt::bound || hunt == Hunt::pounce || rushTimer > 0) {
            a.play(Act::run);
        } else if (ballWrestling || pondLocked) {
            a.play(Act::idle);
        } else if (moving) {
            if (a.act == Act::sleep && a.t > 1.5f && dist < 110 * k)
                a.play(Act::wake, true);
            else
                a.play(unit > runThreshold ? Act::run : Act::walk);
        } else if ((movieActive && std::hypot(focus.x() - m.cat2Pos.x(), focus.y() - m.cat2Pos.y()) < 14.0 &&
                    smoothSpeed < 18.0) ||
                   (roamMode && yarnOn && (ballAct == BallAct::roam || ballAct == BallAct::pond) &&
                    smoothSpeed < 16.0)) {
            a.play(Act::sit);
        } else if (followMode && a.act == Act::sleep && idleTime < .15) {
            a.play(Act::wake, true);
        } else if (followMode && idleTime > sleepAfter) {
            a.play(Act::sleep);
        } else if (followMode && (t - m.sit < 1.2 || idleTime > std::min(5.0, idleSetting * .55))) {
            if (idleTime > nextStretch && idleTime < sleepAfter - 2.0) {
                nextStretch = idleTime + randomRange(13, 21);
                a.play(Act::stretch, true);
            } else {
                a.play(Act::sit);
            }
        } else {
            a.play(Act::idle);
        }

        a.gait = a.act == Act::run ? clamp(float(unit / 120.0), 1.9f, 3.6f)
                                   : clamp(float(unit / 55.0), 1.1f, 2.6f);
        a.step(float(dt));
        m.cat2Heading = a.heading;

        stalkWeight += ((hunt == Hunt::stalk ? 1.0f : 0.0f) - stalkWeight) *
                       float(1 - std::exp(-(hunt == Hunt::stalk ? 16.0 : 14.0) * dt));
        boundWeight += ((hunt == Hunt::bound ? 1.0f : 0.0f) - boundWeight) *
                       float(1 - std::exp(-(hunt == Hunt::bound ? 18.0 : 12.0) * dt));
        pounceWeight += ((hunt == Hunt::pounce ? 1.0f : 0.0f) - pounceWeight) *
                        float(1 - std::exp(-(hunt == Hunt::pounce ? 20.0 : 12.0) * dt));
        wrestleWeight += ((ballWrestling ? 1.0f : 0.0f) - wrestleWeight) *
                         float(1 - std::exp(-(ballWrestling ? 7.5 : 8.5) * dt));
        bool pfBuddyNow = Player::isCatInPlayFight(m.playFight, 1);
        playFightWeight += ((pfBuddyNow ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfBuddyNow ? 10.0 : 9.0) * dt));
        double seatErr = std::hypot(focus.x() - m.cat2Pos.x(), focus.y() - m.cat2Pos.y());
        bool movieSeated = movieActive && seatErr < 16.0 && smoothSpeed < 20.0;
        bool pfCompNow = Player::isCatInPlayFight(m.playFight, 2);
        playFightWeight += ((pfCompNow ? 1.0f : 0.0f) - playFightWeight) *
                           float(1 - std::exp(-(pfCompNow ? 10.0 : 9.0) * dt));
        movieWeight += ((movieSeated ? 1.0f : 0.0f) - movieWeight) *
                       float(1 - std::exp(-(movieSeated ? 6.0 : 9.0) * dt));

        if (ballWrestling) {
            Pose bp = Player::makeBellyPose(a.pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            out.holdBall = true;
            out.holdBallIdx = targetBallIdx;
            out.ballWrestling = true;
            out.holdBallPos = Player::rigPointToScreen(V3(5.0f, 0.0f, 4.0f), bp, a.heading, m.cat2Pos, k);
        }

        // Subtle non-disruptive hover ear-flick & glance during free roam
        QPointF torso = m.cat2Pos + QPointF(0, -18.0 * k);
        double dCenter = std::hypot(m.pos.x() - torso.x(), m.pos.y() - torso.y());
        float targetGlance = 0.0f;
        if (!roamMode) {
            earFlickAt = -10;
        } else if (!m.held && !ballWrestling && hunt != Hunt::bound && hunt != Hunt::pounce &&
                   rushTimer <= 0 && dCenter < 78.0 * k) {
            float toMouse = float(std::atan2(-(m.pos.y() - m.cat2Pos.y()) / .62, m.pos.x() - m.cat2Pos.x()));
            targetGlance = clamp(wrapAngle(toMouse - a.heading), -.22f, .22f);
            if (t >= subtleCooldown) {
                earFlickAt = t;
                subtleCooldown = t + randomRange(3.2, 5.5);
            }
        }
        float targetFallPitch = 0.0f;
        bool fallActive = !movieActive && m.lastFallAt >= 0 && t - m.lastFallAt < .85;
        if (fallActive && !ballWrestling && hunt != Hunt::bound && hunt != Hunt::pounce) {
            double dFall = std::hypot(m.lastFallPos.x() - m.cat2Pos.x(), m.lastFallPos.y() - m.cat2Pos.y());
            if (dFall < 480.0) {
                float toFall = float(std::atan2(-(m.lastFallPos.y() - m.cat2Pos.y()) / .62,
                                                m.lastFallPos.x() - m.cat2Pos.x()));
                targetGlance = clamp(wrapAngle(toFall - a.heading), -.48f, .48f);
                double dyUp = m.cat2Pos.y() - m.lastFallPos.y();
                targetFallPitch = dyUp > 20.0 ? clamp(float(dyUp / 600.0), .08f, .36f) : 0.0f;
                if (m.lastFallLanded && dFall < 340.0 && m.lastFallAt > seenFallLandAt) {
                    seenFallLandAt = m.lastFallAt;
                    fallStartleAt = t;
                    earFlickAt = t;
                }
            }
        }
        fallLookPitch += (targetFallPitch - fallLookPitch) * float(1 - std::exp(-9.0 * dt));
        subtleGlanceYaw += (targetGlance - subtleGlanceYaw) * float(1 - std::exp(-7.0 * dt));
        bool earFlickActive = roamMode && earFlickAt >= 0 && t - earFlickAt < .38;
        bool fallStartleActive = !movieActive && fallStartleAt >= 0 && t - fallStartleAt < .48;

        out.stalking = hunt == Hunt::stalk;
        out.bounding = hunt == Hunt::bound;
        out.pouncing = hunt == Hunt::pounce;
        out.roaming = roamMode && yarnOn && ballAct == BallAct::roam;
        out.atPond = roamMode && yarnOn && ballAct == BallAct::pond;
        out.pondClimbing = pondClimbingNow;
        out.pondPerched = pondPerchedNow;
        out.watchingMovie = movieActive;
        out.followingMouse = followMode;
        out.asleep = followMode && a.act == Act::sleep && a.t > 1.0f && !moving && hunt == Hunt::none &&
                     !m.held && smoothSpeed < 8.0 && !fallStartleActive;
        bool questionActive = !movieActive && m.questionAt >= 0 && t - m.questionAt < 1.5;
        bool exclaimActive = !movieActive && m.exclaimAt >= 0 && t - m.exclaimAt < 1.1;
        bool bannerActive = m.cat2BannerAt >= 0 && t - m.cat2BannerAt < 1.6;
        if (movieActive) {
            out.active = moving || seatErr > 10.0 || std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) > 4.0 ||
                         movieWeight < .98f || m.stalkProp[2].active;
        } else if (followMode) {
            out.active = !out.asleep &&
                         (moving || hunt != Hunt::none || dragging || bannerActive || questionActive ||
                          exclaimActive || fallLookPitch > .01f || fallStartleActive ||
                          (Player::hasDuration(a.act) && !Player::isFinished(a)) ||
                          std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) > 2.0 || idleTime < .25);
        } else {
            out.active = moving || hunt != Hunt::none || rushTimer > 0 || ballWrestling || wrestleWeight > .02f ||
                         boundWeight > .02f || earFlickActive || fallLookPitch > .01f || fallStartleActive ||
                         m.stalkProp[2].active || questionActive ||
                         exclaimActive || bannerActive || (yarnOn && ballAct == BallAct::pond) ||
                         std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) > 2.0;
        }
        return out;
    }

    RigFrame buildLive(const Style &style, const Motion &m) {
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
        if (boundWeight > .01f)
            pose = Player::mixPose(pose, Player::makeBoundPose(pose, boundPhase), boundWeight);
        if (pounceWeight > .01f) {
            float p = clamp01(float(huntT / max(.1, pounceDuration)));
            float arc = sin(PI * p);
            float pawZ = 5.0f + 11.0f * arc;
            Pose pp = pose;
            pp.hip = V3(-20.0f, 0.0f, 27.0f + arc * 6.0f);
            pp.chest = V3(15.0f, 0.0f, 31.0f + arc * 7.0f);
            pp.head = V3(30.0f, 0.0f, 45.0f + arc * 4.0f);
            pp.fl = V3(28.0f + 3.0f * arc, 6.2f, pawZ);
            pp.fr = V3(28.0f + 3.0f * arc, -6.2f, pawZ);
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
        if (movieWeight < .2f && hunt == Hunt::none && !ballWrestling) {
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
        if (playFightWeight > .01f) {
            EyeMode em = a.eyes();
            Player::applyPlayFightPose(m, 2, nowT, pose, playFightWeight, em);
            return Rig::Build(pose, style, a.heading, em, -1, a.time);
        } else if (wrestleWeight > .01f) {
            Pose bp = Player::makeBellyPose(pose, wrestleSide, float(ballActT), kickEnv, kickPhase, biteChomp,
                                            pauseLook);
            pose = Player::mixPose(pose, bp, wrestleWeight);
        } else if (pondWeight > .01f && hunt == Hunt::none) {
            Pose dp = pose;
            if (ballAct == BallAct::pond && pondStage == PondStage::climb)
                dp = Player::makePondClimbPose(pose, float(std::clamp(pondStageT / .62, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::dismount)
                dp = Player::makePondDismountPose(pose, float(std::clamp(pondStageT / .42, 0.0, 1.0)));
            else if (ballAct == BallAct::pond && pondStage == PondStage::approach)
                dp = Player::makePondPeerPose(pose, float(nowT));
            else
                dp = Player::makePondDipPose(pose, pondLookYaw, dipBurstLeft > 0 ? dipPhase : 0.0f, dipRight,
                                             pawShaking ? pawShakePhase : 0.0f);
            pose = Player::mixPose(pose, dp, pondWeight);
        } else if (movieWeight > .01f && wrestleWeight <= .01f) {
            Pose mp = pose;
            mp.headPitch = .29f + .04f * sin(float(nowT) * .45f + .6f);
            double gc = std::fmod(nowT, 12.5);
            float glanceW = gc > 10.6 ? smooth(float((gc - 10.6) / .25)) * (1.0f - smooth(float((gc - 12.2) / .25))) : 0.0f;
            float movieYaw = .10f + .12f * sin(float(nowT) * .52f + .5f);
            mp.headYaw = movieYaw + (-0.25f - movieYaw) * glanceW;
            mp.headRoll = .05f * sin(float(nowT) * .37f + .8f) - .10f * glanceW;
            mp.tailSide = -.42f + .18f * sin(float(nowT) * 1.08f + 1.0f);
            mp.tailUp = .20f;
            mp.tailWave = .11f;
            pose = Player::mixPose(pose, mp, movieWeight);
        }
        if (movieWeight < .2f && abs(subtleGlanceYaw) > .005f && !ballWrestling)
            pose.headYaw += subtleGlanceYaw * (stalkWeight > .2f ? .35f : .85f);
        if (movieWeight < .2f && fallLookPitch > .005f && !ballWrestling)
            pose.headPitch += fallLookPitch;
        if (movieWeight < .2f && fallStartleAt >= 0 && nowT - fallStartleAt < .45 && !ballWrestling) {
            float arc = sin(PI * clamp01(float((nowT - fallStartleAt) / .30)));
            pose.head.z += 2.6f * arc;
            pose.earBack = clamp(pose.earBack - .22f * arc, -.15f, 1.0f);
        }
        if (movieWeight < .2f && earFlickAt >= 0 && nowT - earFlickAt < .38 && !ballWrestling) {
            float u = float((nowT - earFlickAt) / .38);
            float ef = sin(PI * u) * (.65f + .35f * sin(u * 3.0f * PI));
            pose.earBack = clamp(pose.earBack + .32f * ef, -.15f, 1.0f);
            pose.headRoll += .06f * ef;
            pose.tailSide += .14f * ef;
        }
        return Rig::Build(pose, style, a.heading, a.eyes(), -1, a.time);
    }
};
thread_local CompanionPlayer liveCompanion;

/** @brief Build 3 distinct contrasting coats for the top-shelf mischief cats. */
static Style makeShelfCatStyle(int idx, const QVariantMap &s) {
    QVariantMap c;
    c["animal"] = "cat";
    switch (std::clamp(idx, 0, 2)) {
    case 0: // Siamese
        c["pattern"] = "points";
        c["fur"] = "F3E7D3";
        c["fur2"] = "4E3930";
        c["eye"] = "6FB6E8";
        c["pupil"] = "171310";
        c["inner"] = "7C6053";
        c["accessory"] = "collar";
        c["accessoryColor"] = "14B8A6";
        break;
    case 1: // Silver Tabby
        c["pattern"] = "tabby";
        c["fur"] = "9CA8B8";
        c["fur2"] = "F4F6F9";
        c["eye"] = "E8B23A";
        c["pupil"] = "171310";
        c["inner"] = "E6A9AA";
        c["accessory"] = "bow";
        c["accessoryColor"] = "F59E0B";
        break;
    default: // Peachy Cream
        c["pattern"] = "patches";
        c["fur"] = "FAF3E8";
        c["fur2"] = "EE9E5E";
        c["eye"] = "6DC478";
        c["pupil"] = "171310";
        c["inner"] = "EDA8A0";
        c["accessory"] = "collar";
        c["accessoryColor"] = "FB7185";
        break;
    }
    c["outline"] = "FAFAF7";
    c["chub"] = 1.0;
    c["head"] = 0.95;
    c["ears"] = 0.88;
    c["tail"] = 1.0;
    c["fluff"] = 1.0;
    c["eyeSize"] = 1.04;
    c["pupilSize"] = .72;
    c["nose"] = true;
    c["whiteOutline"] = s.value("whiteOutline", false);
    return Style(c);
}

/** @brief Top-shelf mischief cats patrolling along the top edge and shoving props off. */
struct ShelfManager {
    static constexpr float kEdgeAmp = 16.5f;
    static constexpr float kEdgeDuty = 0.66f;
    struct CatState {
        Animator a{};
        double stateDur = 2.0;
        double walkDir = 1.0;
        double walkSpeed = 46.0;
        double curSpeed = 0.0;
        double pushSide = -1.0; // -1 stands left (pushes right), +1 stands right (pushes left)
        int nudgesLeft = 1;
        bool nudgeHit = false;
        bool shoveHit = false;
        bool firstMission = true;
        bool pawRight = true;
        bool perchLoaf = false;
        float wanted = 0.0f;
        float walkPhase = 0.0f;
        float walkWeight = 0.0f;
        float turnStepPhase = 0.0f;
        float turnStepWeight = 0.0f;
        float turnSign = 1.0f;
        float perchWeight = 0.0f;
        float perchLookYaw = 0.0f;
        float inspectWeight = 0.0f;
        float pushWeight = 0.0f;
        float watchWeight = 0.0f;
        float pushPhase = 0.0f;
        bool pushIsShove = false;
        float viewerYaw = 0.0f;
        float watchYaw = 0.0f;
        double nextSlipAt = 8.0;
        double slipT = -1.0;
        double slipDur = 0.78;
        float slipDir = 1.0f;
        double nextGlanceAt = 3.5;
        double glanceT = -1.0;
        double glanceDur = 1.6;
        float glanceYaw = 0.0f;
        float glancePitch = 0.0f;
        int extraId = -1;
        double shelfY = 32.0;
    };
    std::array<CatState, Motion::kMaxShelfCats> cats{};
    double previous = -1;
    double nowT = 0;
    double propSpawnCooldown = 0;
    int lastPropKind = -1;
    bool initialized = false;

    void reset() {
        previous = -1;
        nowT = 0;
        propSpawnCooldown = 0;
        lastPropKind = -1;
        initialized = false;
        for (int i = 0; i < Motion::kMaxShelfCats; ++i) {
            cats[i] = CatState{};
            cats[i].a.heading = i % 2 == 1 ? PI : 0.0f;
            cats[i].wanted = cats[i].a.heading;
            cats[i].nextSlipAt = 7.0 + i * 3.5;
            cats[i].nextGlanceAt = 2.5 + i * 1.8;
            cats[i].a.gait = 1.0f;
            cats[i].a.play(Act::idle);
        }
    }

    /** @brief Compute narrow-rail paw trajectory with constant stance speed and cautious front touchdown. */
    static V3 edgeFoot(float p, float amp, float lift, bool isFront) {
        p = frac(p);
        if (p < kEdgeDuty)
            return V3(amp * (1.0f - 2.0f * p / kEdgeDuty), 0.0f, 0.0f);
        float q = (p - kEdgeDuty) / (1.0f - kEdgeDuty);
        if (isFront) {
            float reach = q < .76f ? smooth(q / .76f) * .94f : (.94f + .06f * smooth((q - .76f) / .24f));
            float arc = sin(PI * std::pow(q, .78f));
            float lateralClear = sin(PI * q) * 1.4f;
            return V3(amp * (-1.0f + 2.0f * reach), lateralClear, lift * arc);
        }
        float reach = smooth(q);
        float arc = sin(PI * q);
        float lateralClear = sin(PI * q) * 1.1f;
        return V3(amp * (-1.0f + 2.0f * reach), lateralClear, lift * arc);
    }

    /** @brief Lowered sleek neutral standing stance aligned to the narrow top ledge. */
    static Pose makeEdgeStandPose(const Pose &base, float time, float glanceYaw, float glancePitch) {
        Pose p = base;
        float b = sin(time * 2.2f);
        p.hip = V3(-18.0f, 0.0f, 23.8f + b * .4f);
        p.chest = V3(12.0f, 0.0f, 24.0f + b * .4f);
        p.head = V3(25.5f, 0.0f, 37.5f + b * .4f);
        p.hipR = 13.8f;
        p.chestR = 12.8f;
        p.fl = V3(12.0f, 2.2f, 5.0f);
        p.fr = V3(12.0f, -2.2f, 5.0f);
        p.hl = V3(-16.5f, 2.5f, 5.0f);
        p.hr = V3(-16.5f, -2.5f, 5.0f);
        p.rollX = 0.0f;
        p.rollY = 0.0f;
        p.lift = 0.0f;
        p.squash = b * .01f;
        p.headPitch = -.10f + glancePitch;
        p.headYaw = clamp(glanceYaw, -.65f, .65f);
        p.headRoll = clamp(glanceYaw * .14f, -.12f, .12f);
        p.tailBase = V3(-12.0f, 0.0f, 2.5f);
        p.tailUp = -.06f + .05f * sin(time * 1.5f);
        p.tailCurl = .05f;
        p.tailSide = sin(time * 1.2f) * .28f;
        p.tailSideCurl = sin(time * 1.2f - .8f) * .12f;
        p.tailWave = .20f;
        return p;
    }

    /** @brief Real 4-beat direct-register narrow single-track catwalk with dynamic tail counterbalance. */
    static Pose makeEdgeWalkPose(const Pose &base, float walkPhase, float time, float slipEnv, float slipDir,
                                 float glanceYaw, float glancePitch) {
        Pose p = base;
        float pFL = walkPhase;
        float pHR = walkPhase + .22f;
        float pFR = walkPhase + .50f;
        float pHL = walkPhase + .72f;
        V3 fFL = edgeFoot(pFL, kEdgeAmp, 9.5f, true);
        V3 fFR = edgeFoot(pFR, kEdgeAmp, 9.5f, true);
        V3 fHL = edgeFoot(pHL, kEdgeAmp, 7.5f, false);
        V3 fHR = edgeFoot(pHR, kEdgeAmp, 7.5f, false);
        p.fl = V3(12.0f + fFL.x, 2.1f + fFL.y, 5.0f + fFL.z);
        p.fr = V3(12.0f + fFR.x, -2.1f - fFR.y, 5.0f + fFR.z);
        p.hl = V3(-16.5f + fHL.x, 2.5f + fHL.y, 5.0f + fHL.z);
        p.hr = V3(-16.5f + fHR.x, -2.5f - fHR.y, 5.0f + fHR.z);

        float w = walkPhase * 2.0f * PI;
        float hipBob = sin(w * 2.0f - .7f) * 1.4f;
        float chestBob = sin(w * 2.0f + .4f) * 1.3f;
        p.hip = V3(-18.5f, -sin(w) * 2.0f, 23.8f + hipBob - 2.2f * slipEnv);
        p.chest = V3(12.5f, sin(w) * 1.5f, 24.0f + chestBob - 3.0f * slipEnv);
        p.head = V3(26.0f, sin(w) * .35f, 37.5f + sin(w * 2.0f) * .35f - 2.4f * slipEnv);
        p.hipR = 13.8f;
        p.chestR = 12.8f;
        p.rollX = -sin(w) * .055f + slipDir * .19f * slipEnv;
        p.rollY = 0.0f;
        p.lift = 0.0f;
        p.squash = sin(w * 2.0f + .5f) * .025f - .06f * slipEnv;

        p.headPitch = -.10f + glancePitch - .12f * slipEnv;
        p.headYaw = clamp(glanceYaw, -.65f, .65f);
        p.headRoll = sin(w) * .04f - slipDir * .14f * slipEnv + clamp(glanceYaw * .14f, -.12f, .12f);
        p.earBack = clamp(-.04f + .36f * slipEnv, -.15f, 1.0f);

        p.tailBase = V3(-12.0f, 0.0f, 2.5f);
        p.tailUp = -.08f + .08f * sin(w * 2.0f + .5f) + .18f * slipEnv;
        p.tailCurl = .045f + .025f * cos(w) - .02f * slipEnv;
        p.tailSide = -sin(w - .35f) * .52f - slipDir * 1.05f * slipEnv;
        p.tailSideCurl = -sin(w - 1.1f) * .22f - slipDir * .28f * slipEnv;
        p.tailWave = .26f + .10f * sin(time * 1.4f);
        return p;
    }

    /** @brief Careful in-place narrow-rail 180-degree pivot with delicate steps and counter-swinging tail. */
    static Pose makeEdgeTurnPose(const Pose &base, float turnPhase, float turnSign) {
        Pose p = base;
        float w = turnPhase * 2.0f * PI;
        float lA = max(0.0f, sin(w)) * 4.5f;
        float lB = max(0.0f, sin(w + PI)) * 4.5f;
        p.hip = V3(-16.5f, 0.0f, 23.5f);
        p.chest = V3(11.0f, 0.0f, 23.8f);
        p.head = V3(24.0f, 0.0f, 37.0f);
        p.hipR = 13.8f;
        p.chestR = 12.8f;
        p.fl = V3(11.0f + sin(w) * 2.2f, 2.2f, 5.0f + lA);
        p.fr = V3(11.0f - sin(w) * 2.2f, -2.2f, 5.0f + lB);
        p.hl = V3(-15.0f - sin(w) * 2.0f, 2.4f, 5.0f + lB * .8f);
        p.hr = V3(-15.0f + sin(w) * 2.0f, -2.4f, 5.0f + lA * .8f);
        p.rollX = turnSign * .08f * sin(w);
        p.lift = 0.0f;
        p.headPitch = -.14f;
        p.headYaw = turnSign * .28f;
        p.tailBase = V3(-12.0f, 0.0f, 2.5f);
        p.tailUp = .04f;
        p.tailCurl = .05f;
        p.tailSide = -turnSign * .78f;
        p.tailSideCurl = -turnSign * .20f;
        p.tailWave = .18f;
        return p;
    }

    /** @brief Monorail cat loaf or alert narrow-ledge crouch overlooking the screen. */
    static Pose makeEdgePerchPose(const Pose &base, bool loafMode, float time, float lookYaw) {
        Pose p = base;
        p.rollX = 0.0f;
        p.rollY = 0.0f;
        p.lift = 0.0f;
        if (loafMode) {
            float b = sin(time * 1.8f);
            p.hip = V3(-12.0f, 0.0f, 17.0f + b * .4f);
            p.chest = V3(7.0f, 0.0f, 18.5f + b * .4f);
            p.head = V3(19.0f, 0.0f, 34.5f + b * .6f);
            p.hipR = 15.5f;
            p.chestR = 13.8f;
            p.fl = V3(13.0f, 3.8f, 5.0f);
            p.fr = V3(13.0f, -3.8f, 5.0f);
            p.hl = V3(-6.0f, 5.5f, 5.0f);
            p.hr = V3(-6.0f, -5.5f, 5.0f);
            p.headPitch = -.12f;
            p.headYaw = clamp(lookYaw, -.55f, .55f);
            p.headRoll = clamp(lookYaw * .12f, -.10f, .10f);
            p.tailBase = V3(-12.5f, 0.0f, -4.0f);
            p.tailUp = -.06f;
            p.tailCurl = .06f;
            p.tailSide = .72f + .14f * sin(time * 1.1f);
            p.tailSideCurl = .32f;
            p.tailWave = .12f;
        } else {
            float b = sin(time * 2.2f);
            p.hip = V3(-15.0f, 0.0f, 22.5f + b * .4f);
            p.chest = V3(11.0f, 0.0f, 23.0f + b * .4f);
            p.head = V3(23.5f, 0.0f, 36.8f + b * .5f);
            p.hipR = 13.8f;
            p.chestR = 12.8f;
            p.fl = V3(12.0f, 2.6f, 5.0f);
            p.fr = V3(12.0f, -2.6f, 5.0f);
            p.hl = V3(-15.5f, 2.6f, 5.0f);
            p.hr = V3(-15.5f, -2.6f, 5.0f);
            p.headPitch = -.26f;
            p.headYaw = clamp(lookYaw, -.62f, .62f);
            p.headRoll = clamp(lookYaw * .14f, -.12f, .12f);
            p.tailBase = V3(-12.0f, 0.0f, 0.0f);
            p.tailUp = .05f;
            p.tailCurl = .10f;
            p.tailSide = .45f * sin(time * 1.3f);
            p.tailSideCurl = .15f * sin(time * 1.3f - .6f);
            p.tailWave = .22f;
        }
        return p;
    }

    static Pose makeShelfInspectPose(const Pose &base, float viewerYaw) {
        Pose ip = base;
        ip.hip = V3(-18.0f, 0.0f, 23.8f);
        ip.chest = V3(12.0f, 0.0f, 24.0f);
        ip.head = V3(25.5f, 0.0f, 37.5f);
        ip.hipR = 13.8f;
        ip.chestR = 12.8f;
        ip.fl = V3(12.0f, 2.4f, 5.0f);
        ip.fr = V3(12.0f, -2.4f, 5.0f);
        ip.hl = V3(-16.5f, 2.5f, 5.0f);
        ip.hr = V3(-16.5f, -2.5f, 5.0f);
        ip.lift = 0.0f;
        ip.headYaw = clamp(viewerYaw, -.9f, .9f);
        ip.headPitch = .02f;
        ip.headRoll = clamp(viewerYaw * .16f, -.14f, .14f);
        ip.earBack = -.06f;
        ip.eyeOpen = 1.0f;
        ip.tailBase = V3(-12.0f, 0.0f, 2.5f);
        ip.tailUp = .02f;
        ip.tailCurl = .06f;
        ip.tailSide = clamp(-viewerYaw * .25f, -.35f, .35f);
        ip.tailWave = .18f;
        return ip;
    }

    static Pose makeShelfPushPose(const Pose &base, bool pawRight, float p, bool isShove) {
        p = clamp01(p);
        Pose pp = base;
        pp.hip = V3(-18.0f, 0.0f, 23.8f);
        pp.chest = V3(12.0f, 0.0f, 24.0f);
        pp.head = V3(25.5f, 0.0f, 37.5f);
        pp.hipR = 13.8f;
        pp.chestR = 12.8f;
        pp.fl = V3(12.0f, 2.4f, 5.0f);
        pp.fr = V3(12.0f, -2.4f, 5.0f);
        pp.hl = V3(-16.5f, 2.5f, 5.0f);
        pp.hr = V3(-16.5f, -2.5f, 5.0f);
        pp.lift = 0.0f;
        float reach = isShove ? 30.0f : 23.0f;
        float ext = 0.0f;
        float liftZ = 0.0f;
        if (p < .32f) {
            float u = smooth(p / .32f);
            ext = u * 6.0f;
            liftZ = u * (isShove ? 15.0f : 12.0f);
        } else if (p < .58f) {
            float u = smooth((p - .32f) / .26f);
            ext = 6.0f + u * (reach - 14.0f);
            liftZ = (isShove ? 15.0f : 12.0f) * (1.0f - u * .65f);
        } else {
            float u = smooth((p - .58f) / .42f);
            ext = (reach - 8.0f) * (1.0f - u);
            liftZ = (isShove ? 5.2f : 4.2f) * (1.0f - u);
        }
        float sideY = pawRight ? -3.6f : 3.6f;
        V3 activePaw(11.5f + ext, sideY, 5.0f + liftZ);
        if (pawRight)
            pp.fr = activePaw;
        else
            pp.fl = activePaw;
        pp.headPitch = -.14f;
        pp.chest.x += ext * .12f;
        pp.head.x += ext * .14f;
        pp.earBack = -.08f;
        pp.eyeOpen = 1.0f;
        pp.tailBase = V3(-12.0f, 0.0f, 2.5f);
        pp.tailUp = .02f;
        pp.tailCurl = .06f;
        // Counter-sway the tail opposite the pushing paw to stay balanced on the thin rail.
        float swayAmt = clamp(ext / 24.0f, 0.0f, 1.0f);
        pp.tailSide = (pawRight ? .48f : -.48f) * (.35f + .65f * swayAmt);
        pp.tailSideCurl = (pawRight ? .16f : -.16f) * swayAmt;
        pp.tailWave = .16f;
        return pp;
    }

    static Pose makeShelfWatchPose(const Pose &base, float lookYaw) {
        Pose wp = base;
        wp.hip = V3(-14.5f, 0.0f, 25.5f);
        wp.chest = V3(13.5f, 0.0f, 20.5f);
        wp.head = V3(26.5f, 0.0f, 23.0f);
        wp.hipR = 13.8f;
        wp.chestR = 12.8f;
        wp.lift = 0.0f;
        wp.headPitch = -.52f;
        wp.headYaw = clamp(lookYaw, -.55f, .55f);
        wp.headRoll = clamp(lookYaw * .14f, -.12f, .12f);
        wp.earBack = -.10f;
        wp.eyeOpen = 1.0f;
        wp.fl = V3(14.0f, 2.6f, 5.5f);
        wp.fr = V3(14.0f, -2.6f, 5.5f);
        wp.hl = V3(-14.5f, 2.6f, 5.5f);
        wp.hr = V3(-14.5f, -2.6f, 5.5f);
        wp.tailBase = V3(-12.0f, 0.0f, 2.5f);
        wp.tailUp = .08f;
        wp.tailCurl = .06f;
        wp.tailSide = clamp(-lookYaw * .40f, -.45f, .45f);
        wp.tailWave = .18f;
        return wp;
    }

    bool spawnRestingProp(Motion &m, double shelfY, double viewW, double t, double sk) {
        int slot = -1;
        for (int i = 0; i < Motion::kMaxShelfProps; ++i) {
            if (!m.shelfProps[i].active) {
                slot = i;
                break;
            }
        }
        if (slot < 0)
            return false;
        double leftMin = std::min(viewW * .35, 76.0);
        double leftMax = std::max(leftMin + 8.0, viewW * .39);
        double rightMax = std::max(viewW * .65, viewW - 76.0);
        double rightMin = std::min(rightMax - 8.0, viewW * .61);
        double bestX = leftMin;
        bool found = false;
        for (int tries = 0; tries < 24; ++tries) {
            bool leftWing = (tries % 2 == 0) ? (randomRange(0, 1) < .5) : (tries < 12);
            double x = leftWing ? randomRange(leftMin, leftMax) : randomRange(rightMin, rightMax);
            if (x > viewW * .41 && x < viewW * .59)
                continue;
            bool ok = true;
            for (const auto &p : m.shelfProps) {
                if (!p.active || (p.state != ShelfProp::State::resting && p.state != ShelfProp::State::wobbling))
                    continue;
                if (std::abs(p.pos.x() - x) < 130.0) {
                    ok = false;
                    break;
                }
            }
            if (ok && tries < 14) {
                for (const auto &sc : m.shelfCats) {
                    if (sc.active && std::abs(sc.pos.x() - x) < 90.0) {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok || tries == 23) {
                bestX = x;
                found = true;
                break;
            }
        }
        if (!found)
            bestX = leftMin;
        int kind = int(randomRange(0, 6)) % 6;
        if (kind == lastPropKind)
            kind = (kind + 1) % 6;
        lastPropKind = kind;
        ShelfProp &sp = m.shelfProps[slot];
        sp = ShelfProp{};
        sp.active = true;
        sp.kind = kind;
        sp.state = ShelfProp::State::resting;
        sp.pos = QPointF(bestX, shelfY);
        sp.bornAt = t;
        sp.stateAt = t;
        sp.scale = std::clamp(sk / .65625, .7, 1.35);
        return true;
    }

    ShelfStep step(Motion &m, const QVariantMap &s, double t, QSize viewport) {
        ShelfStep out{};
        double viewW = std::max(240.0, double(viewport.width()));
        double viewH = std::max(240.0, double(viewport.height()));
        bool shelfOn = s.value("shelfCats", true).toBool();
        bool inMovie = s.value("movieMode").toBool() || m.fullscreenActive;
        const QVariantList extraList = s.value("extraCats").toList();
        struct ExtraShelfSpec {
            int id;
            int listIdx;
            int preset;
            double sizePx;
        };
        std::vector<ExtraShelfSpec> extraShelf;
        for (int li = 0; li < extraList.size() && int(extraShelf.size()) < Motion::kMaxExtraCats; ++li) {
            const QVariantMap entry = extraList[li].toMap();
            if (entry.value("role").toString() == QStringLiteral("shelf")) {
                extraShelf.push_back({entry.value("id", li + 1).toInt(), li, entry.value("preset", 0).toInt(),
                                      std::clamp(entry.value("size", 42.0).toDouble(), 24.0, 100.0)});
            }
        }
        if ((!shelfOn && extraShelf.empty()) || inMovie) {
            for (auto &sc : m.shelfCats) {
                sc.active = false;
                sc.targetProp = -1;
            }
            for (auto &sp : m.shelfProps)
                sp.active = false;
            initialized = false;
            previous = t;
            return out;
        }
        double dt = previous < 0 ? (1.0 / 60.0) : std::clamp(t - previous, .001, .04);
        previous = t;
        nowT = t;

        int wantBuiltIn = shelfOn ? std::clamp(s.value("shelfCatCount", 3).toInt(), 1, 3) : 0;
        double shelfY = std::clamp(s.value("shelfY", 32.0).toDouble(), 24.0, std::max(24.0, viewH * .35));
        double fallbackPx = std::clamp(s.value("shelfSize", 42.0).toDouble(), 24.0, 100.0);
        double propScale = std::clamp(s.value("shelfPropSize", 100.0).toDouble() * .01, .5, 2.0);
        double floorY = viewH - 22.0;

        auto initShelfSlot = [&](int i, double xPos, double heading, double firstDur, double sizePx,
                                 int coatKind, int presetIdx, int extraIdx, int extraId) {
            ShelfCat &sc = m.shelfCats[i];
            CatState &cs = cats[i];
            sc = ShelfCat{};
            sc.active = true;
            sc.coatKind = coatKind;
            sc.presetIdx = presetIdx;
            sc.extraIdx = extraIdx;
            sc.sizePx = sizePx;
            sc.pos = QPointF(xPos, shelfY);
            sc.state = 0;
            sc.targetProp = -1;
            sc.stateT = 0;
            sc.heading = heading;
            cs = CatState{};
            cs.extraId = extraId;
            cs.shelfY = shelfY;
            cs.stateDur = firstDur;
            cs.walkDir = std::cos(heading) >= 0.0 ? 1.0 : -1.0;
            cs.walkSpeed = randomRange(38.0, 54.0);
            cs.nextSlipAt = t + 7.0 + i * 2.5;
            cs.nextGlanceAt = t + 2.5 + i * 1.4;
            cs.wanted = float(heading);
            cs.a.heading = float(heading);
            cs.a.gait = 1.0f;
            cs.a.play(Act::idle);
        };

        // Built-in window-edge cats occupy slots 0..2.
        static const double kStartFrac[3] = {.18, .78, .34};
        static const double kFirstDur[3] = {1.2, 4.2, 7.0};
        for (int i = 0; i < 3; ++i) {
            ShelfCat &sc = m.shelfCats[i];
            CatState &cs = cats[i];
            cs.shelfY = shelfY;
            if (i < wantBuiltIn) {
                double sz = std::clamp(s.value(QString("shelfSize%1").arg(i), fallbackPx).toDouble(), 24.0, 100.0);
                if (!sc.active || !initialized || sc.extraIdx >= 0) {
                    initShelfSlot(i, viewW * kStartFrac[i], i == 1 ? PI : 0.0, kFirstDur[i], sz, i, -1, -1, -1);
                } else {
                    sc.sizePx = sz;
                    sc.presetIdx = -1;
                    sc.extraIdx = -1;
                    sc.pos.setY(shelfY);
                }
            } else {
                if (sc.targetProp >= 0 && sc.targetProp < Motion::kMaxShelfProps &&
                    m.shelfProps[sc.targetProp].targetCatIdx == i) {
                    m.shelfProps[sc.targetProp].targetCatIdx = -1;
                }
                sc.active = false;
                sc.targetProp = -1;
                sc.extraIdx = -1;
            }
        }

        // Extra manually added window-edge cats occupy slots 3..8, preserving positions by id.
        std::array<ShelfCat, Motion::kMaxExtraCats> oldExtraSC{};
        std::array<CatState, Motion::kMaxExtraCats> oldExtraCS{};
        for (int e = 0; e < Motion::kMaxExtraCats; ++e) {
            oldExtraSC[e] = m.shelfCats[3 + e];
            oldExtraCS[e] = cats[3 + e];
            int slotIdx = 3 + e;
            if (m.shelfCats[slotIdx].targetProp >= 0 &&
                m.shelfCats[slotIdx].targetProp < Motion::kMaxShelfProps &&
                m.shelfProps[m.shelfCats[slotIdx].targetProp].targetCatIdx == slotIdx) {
                m.shelfProps[m.shelfCats[slotIdx].targetProp].targetCatIdx = -1;
            }
            m.shelfCats[slotIdx].active = false;
            m.shelfCats[slotIdx].extraIdx = -1;
            m.shelfCats[slotIdx].targetProp = -1;
            cats[slotIdx].extraId = -1;
        }
        for (size_t k = 0; k < extraShelf.size(); ++k) {
            const auto &spec = extraShelf[k];
            int slotIdx = 3 + int(k);
            int matched = -1;
            for (int e = 0; e < Motion::kMaxExtraCats; ++e) {
                if (oldExtraSC[e].active && oldExtraCS[e].extraId == spec.id) {
                    matched = e;
                    break;
                }
            }
            if (matched >= 0) {
                m.shelfCats[slotIdx] = oldExtraSC[matched];
                cats[slotIdx] = oldExtraCS[matched];
                m.shelfCats[slotIdx].presetIdx = spec.preset;
                m.shelfCats[slotIdx].extraIdx = spec.listIdx;
                m.shelfCats[slotIdx].sizePx = spec.sizePx;
                m.shelfCats[slotIdx].pos.setY(shelfY);
                cats[slotIdx].shelfY = shelfY;
                if (m.shelfCats[slotIdx].targetProp >= 0 &&
                    m.shelfCats[slotIdx].targetProp < Motion::kMaxShelfProps) {
                    m.shelfProps[m.shelfCats[slotIdx].targetProp].targetCatIdx = slotIdx;
                }
            } else {
                double sx = viewW * (.16 + std::fmod(double(spec.id) * .17, .68));
                if (sx > viewW * .41 && sx < viewW * .59)
                    sx = (spec.id % 2 == 0) ? (viewW * .28) : (viewW * .72);
                initShelfSlot(slotIdx, sx, (spec.id % 2 == 0) ? 0.0 : PI, randomRange(1.8, 3.8), spec.sizePx,
                              spec.id % 3, spec.preset, spec.listIdx, spec.id);
            }
        }
        initialized = true;

        // Keep up to 3 resting/wobbling props along the left and right wings (clear of the center clock).
        int standingProps = 0;
        for (const auto &sp : m.shelfProps) {
            if (sp.active && (sp.state == ShelfProp::State::resting || sp.state == ShelfProp::State::wobbling))
                ++standingProps;
        }
        if (standingProps < 3 && t >= propSpawnCooldown) {
            int burst = (propSpawnCooldown <= 0.0) ? (3 - standingProps) : 1;
            for (int k = 0; k < burst; ++k) {
                if (!spawnRestingProp(m, shelfY, viewW, t, propScale * .65625))
                    break;
            }
            propSpawnCooldown = t + randomRange(4.2, 7.0);
        }

        // Advance shelf props (resting, wobbling, gravity fall + 2 bounces, landed pause, poof).
        bool anyPropDynamic = false;
        for (int i = 0; i < Motion::kMaxShelfProps; ++i) {
            ShelfProp &sp = m.shelfProps[i];
            if (!sp.active)
                continue;
            sp.scale = propScale;
            switch (sp.state) {
            case ShelfProp::State::resting:
                sp.pos.setY(shelfY);
                sp.angle *= std::exp(-12.0 * dt);
                if (std::abs(sp.angle) < .05)
                    sp.angle = 0;
                break;
            case ShelfProp::State::wobbling:
                anyPropDynamic = true;
                sp.pos.setY(shelfY);
                sp.wobblePhase += dt * 15.0;
                sp.wobbleAmp *= std::exp(-3.6 * dt);
                sp.angle = std::sin(sp.wobblePhase) * sp.wobbleAmp;
                if (sp.wobbleAmp < .8) {
                    sp.state = ShelfProp::State::resting;
                    sp.stateAt = t;
                    sp.angle = 0;
                }
                break;
            case ShelfProp::State::falling:
                anyPropDynamic = true;
                sp.vel.ry() += 1280.0 * dt;
                sp.pos += sp.vel * dt;
                sp.angle += sp.angVel * dt;
                if (sp.pos.x() < 28.0) {
                    sp.pos.setX(28.0);
                    sp.vel.rx() = std::abs(sp.vel.x()) * .65;
                    sp.angVel *= -.75;
                } else if (sp.pos.x() > viewW - 28.0) {
                    sp.pos.setX(viewW - 28.0);
                    sp.vel.rx() = -std::abs(sp.vel.x()) * .65;
                    sp.angVel *= -.75;
                }
                m.lastFallPos = sp.pos;
                m.lastFallAt = t;
                if (sp.pos.y() >= floorY) {
                    sp.pos.setY(floorY);
                    if (sp.bounces == 0) {
                        sp.vel.ry() = -std::max(185.0, std::abs(sp.vel.y()) * .36);
                        sp.vel.rx() *= .65;
                        sp.angVel *= .65;
                        sp.bounces = 1;
                        m.lastFallLanded = true;
                        m.lastFallPos = sp.pos;
                        m.lastFallAt = t;
                        out.propBounced = true;
                    } else if (sp.bounces == 1) {
                        sp.vel.ry() = -std::max(80.0, std::abs(sp.vel.y()) * .28);
                        sp.vel.rx() *= .55;
                        sp.angVel *= .55;
                        sp.bounces = 2;
                        out.propBounced = true;
                    } else {
                        sp.state = ShelfProp::State::landed;
                        sp.stateAt = t;
                        sp.vel = {};
                        sp.angVel = 0;
                    }
                    if (sp.state == ShelfProp::State::falling && std::abs(sp.vel.y()) < 65.0 && sp.bounces >= 2) {
                        sp.state = ShelfProp::State::landed;
                        sp.stateAt = t;
                        sp.vel = {};
                        sp.angVel = 0;
                    }
                }
                break;
            case ShelfProp::State::landed:
                anyPropDynamic = true;
                sp.pos.setY(floorY);
                if (t - sp.stateAt >= .65) {
                    sp.state = ShelfProp::State::poofing;
                    sp.stateAt = t;
                }
                break;
            case ShelfProp::State::poofing:
                anyPropDynamic = true;
                if (t - sp.stateAt >= .38) {
                    sp.active = false;
                    sp.targetCatIdx = -1;
                }
                break;
            }
        }

        // Advance each active shelf cat through patrol / perch / approach / inspect / nudge / shove / watchFall.
        for (int i = 0; i < Motion::kMaxShelfCats; ++i) {
            ShelfCat &sc = m.shelfCats[i];
            if (!sc.active)
                continue;
            CatState &cs = cats[i];
            double sk_i = std::clamp(sc.sizePx, 24.0, 100.0) / 64.0;
            double cycleDistPx = (2.0 * kEdgeAmp * 0.64 * sk_i) / kEdgeDuty;
            sc.stateT += dt;
            double desiredSpeed = 0.0;
            double moveDir = cs.walkDir;
            bool clampApproach = false;
            double approachStopX = sc.pos.x();
            bool walkingState = false;

            auto findClaimableProp = [&]() -> int {
                int best = -1;
                double bestD = 1e9;
                for (int pi = 0; pi < Motion::kMaxShelfProps; ++pi) {
                    const ShelfProp &p = m.shelfProps[pi];
                    if (!p.active || p.state != ShelfProp::State::resting || p.targetCatIdx >= 0)
                        continue;
                    double d = std::abs(p.pos.x() - sc.pos.x());
                    if (d < bestD) {
                        bestD = d;
                        best = pi;
                    }
                }
                return best;
            };

            switch (sc.state) {
            case 0: { // patrol
                walkingState = true;
                desiredSpeed = cs.walkSpeed;
                moveDir = cs.walkDir;
                if (sc.pos.x() <= 56.0 && cs.walkDir < 0.0) {
                    sc.pos.setX(56.0);
                    cs.walkDir = 1.0;
                    moveDir = 1.0;
                } else if (sc.pos.x() >= viewW - 56.0 && cs.walkDir > 0.0) {
                    sc.pos.setX(viewW - 56.0);
                    cs.walkDir = -1.0;
                    moveDir = -1.0;
                }
                for (int j = 0; j < Motion::kMaxShelfCats; ++j) {
                    if (j == i || !m.shelfCats[j].active || m.shelfCats[j].state != 0)
                        continue;
                    double dx = m.shelfCats[j].pos.x() - sc.pos.x();
                    if (std::abs(dx) < 68.0 && dx * cs.walkDir > 0) {
                        cs.walkDir = -cs.walkDir;
                        moveDir = cs.walkDir;
                        break;
                    }
                }
                cs.wanted = cs.walkDir >= 0 ? 0.0f : PI;
                if (sc.stateT >= cs.stateDur) {
                    int cand = findClaimableProp();
                    if (cand >= 0 && ((i == 0 && cs.firstMission) || randomRange(0, 1) < .72)) {
                        cs.firstMission = false;
                        ShelfProp &tp = m.shelfProps[cand];
                        tp.targetCatIdx = i;
                        sc.targetProp = cand;
                        cs.pushSide = (tp.pos.x() < viewW * .5) ? -1.0 : 1.0;
                        sc.state = 2;
                        sc.stateT = 0;
                        cs.stateDur = 18.0;
                    } else {
                        sc.state = 1;
                        sc.stateT = 0;
                        cs.perchLoaf = randomRange(0, 1) < .5;
                        cs.stateDur = randomRange(2.4, 4.4);
                        cs.walkSpeed = randomRange(38.0, 54.0);
                    }
                }
                break;
            }
            case 1: { // perch (monorail loaf or alert ledge crouch)
                cs.wanted = -PI * .5f + clamp(float((m.pos.x() - sc.pos.x()) / 900.0), -.35f, .35f);
                float targetLook = clamp(wrapAngle(float(std::atan2(-(m.pos.y() - sc.pos.y()) / .62,
                                                                    m.pos.x() - sc.pos.x())) - cs.a.heading),
                                         -.58f, .58f);
                cs.perchLookYaw += (targetLook - cs.perchLookYaw) * float(1 - std::exp(-7.0 * dt));
                if (sc.stateT >= cs.stateDur) {
                    int cand = findClaimableProp();
                    if (cand >= 0 && randomRange(0, 1) < .65) {
                        ShelfProp &tp = m.shelfProps[cand];
                        tp.targetCatIdx = i;
                        sc.targetProp = cand;
                        cs.pushSide = (tp.pos.x() < viewW * .5) ? -1.0 : 1.0;
                        sc.state = 2;
                        sc.stateT = 0;
                        cs.stateDur = 18.0;
                    } else {
                        sc.state = 0;
                        sc.stateT = 0;
                        cs.stateDur = randomRange(3.2, 5.8);
                        cs.walkSpeed = randomRange(38.0, 54.0);
                    }
                }
                break;
            }
            case 2: { // approachProp
                if (sc.targetProp < 0 || sc.targetProp >= Motion::kMaxShelfProps ||
                    !m.shelfProps[sc.targetProp].active ||
                    (m.shelfProps[sc.targetProp].state != ShelfProp::State::resting &&
                     m.shelfProps[sc.targetProp].state != ShelfProp::State::wobbling)) {
                    sc.targetProp = -1;
                    sc.state = 0;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(2.4, 4.4);
                    break;
                }
                ShelfProp &tp = m.shelfProps[sc.targetProp];
                double standX = std::clamp(tp.pos.x() + cs.pushSide * (20.0 * sk_i + 8.0 * propScale), 44.0,
                                           viewW - 44.0);
                double dx = standX - sc.pos.x();
                if (std::abs(dx) < 5.0 || sc.stateT >= cs.stateDur) {
                    sc.pos.setX(standX);
                    cs.curSpeed = 0.0;
                    sc.vel = {};
                    cs.wanted = cs.pushSide < 0 ? 0.0f : PI;
                    cs.nudgesLeft = 1 + (randomRange(0, 1) < .55 ? 1 : 0);
                    cs.pawRight = cs.pushSide < 0;
                    sc.state = 3;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(.75, 1.15);
                } else {
                    walkingState = true;
                    moveDir = dx >= 0 ? 1.0 : -1.0;
                    cs.walkDir = moveDir;
                    desiredSpeed = std::min(62.0, std::max(24.0, std::abs(dx) * 2.2));
                    clampApproach = true;
                    approachStopX = standX;
                    cs.wanted = moveDir >= 0 ? 0.0f : PI;
                }
                break;
            }
            case 3: { // inspectProp
                cs.wanted = cs.pushSide < 0 ? 0.0f : PI;
                cs.viewerYaw = clamp(wrapAngle(-PI * .5f - cs.a.heading), -.88f, .88f);
                if (sc.targetProp < 0 || !m.shelfProps[sc.targetProp].active) {
                    sc.targetProp = -1;
                    sc.state = 0;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(2.4, 4.4);
                    break;
                }
                if (sc.stateT >= cs.stateDur) {
                    sc.state = 4;
                    sc.stateT = 0;
                    cs.stateDur = .92;
                    cs.nudgeHit = false;
                }
                break;
            }
            case 4: { // nudgeProp
                cs.wanted = cs.pushSide < 0 ? 0.0f : PI;
                cs.pushIsShove = false;
                cs.pushPhase = float(clamp01(sc.stateT / std::max(.1, cs.stateDur)));
                if (sc.targetProp < 0 || !m.shelfProps[sc.targetProp].active ||
                    (m.shelfProps[sc.targetProp].state != ShelfProp::State::resting &&
                     m.shelfProps[sc.targetProp].state != ShelfProp::State::wobbling)) {
                    sc.targetProp = -1;
                    sc.state = 0;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(2.4, 4.4);
                    break;
                }
                ShelfProp &tp = m.shelfProps[sc.targetProp];
                if (sc.stateT >= .38 && !cs.nudgeHit) {
                    cs.nudgeHit = true;
                    tp.pos.rx() = std::clamp(tp.pos.x() + (-cs.pushSide) * 6.5, 42.0, viewW - 42.0);
                    tp.state = ShelfProp::State::wobbling;
                    tp.stateAt = t;
                    tp.wobbleAmp = 15.0;
                    tp.wobblePhase = 0.0;
                    out.propNudged = true;
                }
                if (sc.stateT >= cs.stateDur) {
                    cs.nudgesLeft--;
                    if (cs.nudgesLeft > 0) {
                        sc.stateT = 0;
                        cs.nudgeHit = false;
                    } else {
                        sc.state = 5;
                        sc.stateT = 0;
                        cs.stateDur = .48;
                        cs.shoveHit = false;
                    }
                }
                break;
            }
            case 5: { // shoveProp
                cs.wanted = cs.pushSide < 0 ? 0.0f : PI;
                cs.pushIsShove = true;
                cs.pushPhase = float(clamp01(sc.stateT / std::max(.1, cs.stateDur)));
                if (sc.targetProp >= 0 && sc.targetProp < Motion::kMaxShelfProps &&
                    m.shelfProps[sc.targetProp].active && !cs.shoveHit && sc.stateT >= .18) {
                    ShelfProp &tp = m.shelfProps[sc.targetProp];
                    cs.shoveHit = true;
                    double pdir = -cs.pushSide;
                    tp.pushDir = pdir;
                    tp.state = ShelfProp::State::falling;
                    tp.stateAt = t;
                    tp.vel = QPointF(pdir * randomRange(75.0, 140.0), -randomRange(55.0, 100.0));
                    tp.angVel = pdir * randomRange(250.0, 440.0);
                    tp.bounces = 0;
                    tp.targetCatIdx = -1;
                    sc.watchX = tp.pos.x();
                    sc.watchY = tp.pos.y();
                    m.lastFallPos = tp.pos;
                    m.lastFallAt = t;
                    m.lastFallLanded = false;
                    out.propShoved = true;
                }
                if (sc.stateT >= cs.stateDur) {
                    sc.state = 6;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(1.5, 2.2);
                }
                break;
            }
            default: { // 6 = watchFall
                cs.wanted = -PI * .5f;
                if (sc.targetProp >= 0 && sc.targetProp < Motion::kMaxShelfProps &&
                    m.shelfProps[sc.targetProp].active) {
                    sc.watchX = m.shelfProps[sc.targetProp].pos.x();
                    sc.watchY = m.shelfProps[sc.targetProp].pos.y();
                }
                float toProp = float(std::atan2(-(sc.watchY - sc.pos.y()) / .62, sc.watchX - sc.pos.x()));
                cs.watchYaw = clamp(wrapAngle(toProp - cs.a.heading), -.55f, .55f);
                if (sc.stateT >= cs.stateDur) {
                    sc.targetProp = -1;
                    sc.state = 0;
                    sc.stateT = 0;
                    cs.stateDur = randomRange(3.2, 5.8);
                    cs.walkSpeed = randomRange(38.0, 54.0);
                }
                break;
            }
            }

            // Careful in-place narrow-rail 180-degree turns.
            float turnErr = wrapAngle(cs.wanted - cs.a.heading);
            bool pivoting = walkingState && std::abs(turnErr) > .35f;
            if (pivoting) {
                desiredSpeed = 0.0;
                cs.turnStepPhase = frac(cs.turnStepPhase + float(dt) * 2.6f);
                cs.turnSign = turnErr >= 0.0f ? 1.0f : -1.0f;
            }

            // Occasional micro-slip balance catch during steady patrol away from walls.
            if (sc.state == 0 && !pivoting && cs.slipT < 0.0 && t >= cs.nextSlipAt && sc.pos.x() > 110.0 &&
                sc.pos.x() < viewW - 110.0) {
                cs.slipT = 0.0;
                cs.slipDur = randomRange(.68, .88);
                cs.slipDir = randomRange(0, 1) < .5 ? 1.0f : -1.0f;
                cs.nextSlipAt = t + randomRange(9.0, 16.0);
            }
            float slipEnv = 0.0f;
            if (cs.slipT >= 0.0) {
                cs.slipT += dt;
                if (cs.slipT >= cs.slipDur || !walkingState) {
                    cs.slipT = -1.0;
                } else {
                    slipEnv = sin(PI * clamp01(float(cs.slipT / cs.slipDur)));
                    desiredSpeed *= (1.0 - .92 * slipEnv);
                }
            }

            // Occasional curious downward glance at the screen while strolling along the edge.
            if (walkingState && cs.glanceT < 0.0 && t >= cs.nextGlanceAt) {
                cs.glanceT = 0.0;
                cs.glanceDur = randomRange(1.3, 2.0);
                cs.nextGlanceAt = t + randomRange(3.5, 7.0);
            }
            float wantGlanceYaw = 0.0f, wantGlancePitch = 0.0f;
            if (cs.glanceT >= 0.0) {
                cs.glanceT += dt;
                if (cs.glanceT >= cs.glanceDur || !walkingState) {
                    cs.glanceT = -1.0;
                } else {
                    float gw = smooth(float(cs.glanceT / .25)) *
                               (1.0f - smooth(float((cs.glanceT - (cs.glanceDur - .35)) / .35)));
                    float toCursor = wrapAngle(float(std::atan2(-(m.pos.y() - sc.pos.y()) / .62,
                                                                m.pos.x() - sc.pos.x())) -
                                               cs.a.heading);
                    wantGlanceYaw = clamp(toCursor, -.55f, .55f) * gw;
                    wantGlancePitch = -.18f * gw;
                }
            }
            cs.glanceYaw += (wantGlanceYaw - cs.glanceYaw) * float(1 - std::exp(-6.5 * dt));
            cs.glancePitch += (wantGlancePitch - cs.glancePitch) * float(1 - std::exp(-6.5 * dt));

            // Natural quadrupedal stride cadence ripple when walking steadily.
            if (walkingState && desiredSpeed > 1.0 && !pivoting)
                desiredSpeed *= (1.0 + .10 * std::sin(cs.walkPhase * 4.0 * PI));

            double accelRate = (desiredSpeed < cs.curSpeed) ? 11.0 : 6.5;
            cs.curSpeed += (desiredSpeed - cs.curSpeed) * (1.0 - std::exp(-accelRate * dt));
            if (cs.curSpeed < .4 && desiredSpeed == 0.0)
                cs.curSpeed = 0.0;

            double oldX = sc.pos.x();
            if (cs.curSpeed > 0.0 && walkingState) {
                double nextX = oldX + moveDir * cs.curSpeed * dt;
                if (clampApproach) {
                    if ((moveDir > 0.0 && nextX > approachStopX) || (moveDir < 0.0 && nextX < approachStopX))
                        nextX = approachStopX;
                    nextX = std::clamp(nextX, 44.0, viewW - 44.0);
                } else {
                    nextX = std::clamp(nextX, 56.0, viewW - 56.0);
                }
                sc.pos.setX(nextX);
            }
            double actualDx = sc.pos.x() - oldX;
            sc.vel = QPointF(actualDx / dt, 0.0);
            // Distance-locked gait phase so planted paws lock dead-solid to the window edge.
            cs.walkPhase = frac(cs.walkPhase + float(std::abs(actualDx) / std::max(8.0, cycleDistPx)));

            float turnRate = pivoting ? 6.8f : 9.5f;
            float stepAng = clamp(turnErr * float(1 - std::exp(-turnRate * dt)), -turnRate * float(dt),
                                  turnRate * float(dt));
            cs.a.heading = wrapAngle(cs.a.heading + stepAng);
            cs.a.turnRate += (stepAng / float(dt) - cs.a.turnRate) * float(1 - std::exp(-16.0 * dt));
            sc.heading = cs.a.heading;

            // Keep Animator in idle so blinks, subtle ear twitches, and breathing continue underneath.
            if (cs.a.act != Act::idle)
                cs.a.play(Act::idle);
            cs.a.step(float(dt));

            float wantWalkW = (walkingState && cs.curSpeed > 4.0) ? clamp01(float(cs.curSpeed / 24.0)) : 0.0f;
            cs.walkWeight += (wantWalkW - cs.walkWeight) * float(1 - std::exp(-12.0 * dt));
            cs.turnStepWeight += ((pivoting ? 1.0f : 0.0f) - cs.turnStepWeight) * float(1 - std::exp(-12.0 * dt));
            cs.perchWeight += ((sc.state == 1 ? 1.0f : 0.0f) - cs.perchWeight) * float(1 - std::exp(-7.5 * dt));
            cs.inspectWeight += ((sc.state == 3 ? 1.0f : 0.0f) - cs.inspectWeight) *
                                float(1 - std::exp(-(sc.state == 3 ? 10.0 : 12.0) * dt));
            bool pushing = (sc.state == 4 || sc.state == 5);
            cs.pushWeight += ((pushing ? 1.0f : 0.0f) - cs.pushWeight) *
                             float(1 - std::exp(-(pushing ? 16.0 : 12.0) * dt));
            cs.watchWeight += ((sc.state == 6 ? 1.0f : 0.0f) - cs.watchWeight) *
                              float(1 - std::exp(-(sc.state == 6 ? 9.0 : 10.0) * dt));
            out.active = true;
        }
        if (anyPropDynamic)
            out.active = true;
        return out;
    }

    RigFrame buildLive(int idx, const Style &style) {
        int i = std::clamp(idx, 0, Motion::kMaxShelfCats - 1);
        CatState &cs = cats[i];
        float liveBlink = cs.a.pose.eyeOpen;
        float slipEnv = cs.slipT >= 0.0 ? sin(PI * clamp01(float(cs.slipT / std::max(.05, cs.slipDur)))) : 0.0f;
        Pose pose = makeEdgeStandPose(cs.a.pose, cs.a.time, cs.glanceYaw, cs.glancePitch);
        if (cs.walkWeight > .01f || slipEnv > .01f)
            pose = Player::mixPose(pose,
                                   makeEdgeWalkPose(cs.a.pose, cs.walkPhase, cs.a.time, slipEnv, cs.slipDir,
                                                    cs.glanceYaw, cs.glancePitch),
                                   max(cs.walkWeight, slipEnv));
        if (cs.turnStepWeight > .01f)
            pose = Player::mixPose(pose, makeEdgeTurnPose(cs.a.pose, cs.turnStepPhase, cs.turnSign),
                                   cs.turnStepWeight);
        if (cs.perchWeight > .01f)
            pose = Player::mixPose(pose, makeEdgePerchPose(cs.a.pose, cs.perchLoaf, cs.a.time, cs.perchLookYaw),
                                   cs.perchWeight);
        if (cs.inspectWeight > .01f)
            pose = Player::mixPose(pose, makeShelfInspectPose(cs.a.pose, cs.viewerYaw), cs.inspectWeight);
        if (cs.pushWeight > .01f)
            pose = Player::mixPose(pose, makeShelfPushPose(cs.a.pose, cs.pawRight, cs.pushPhase, cs.pushIsShove),
                                   cs.pushWeight);
        if (cs.watchWeight > .01f)
            pose = Player::mixPose(pose, makeShelfWatchPose(cs.a.pose, cs.watchYaw), cs.watchWeight);
        pose.eyeOpen = min(pose.eyeOpen, liveBlink);
        // Guard top-edge headroom so ears and tails don't clip above y = 0.
        if (cs.shelfY < 48.0) {
            pose.tailUp = min(pose.tailUp, .16f);
            pose.tailCurl = min(pose.tailCurl, .07f);
            pose.lift = min(pose.lift, 3.5f);
        }
        return Rig::Build(pose, style, cs.a.heading, cs.a.eyes(), -1, cs.a.time, .25f);
    }
};
thread_local ShelfManager liveShelf;

/** @brief Autonomous controller for manually added extra floor cats (follow mouse or free-roam). */
struct ExtraFloorManager {
    struct Slot {
        Animator a{};
        int id = -1;
        bool hasPos = false;
        double smoothSpeed = 0.0;
        double roamTimer = 0.0;
        double roamDur = 4.0;
        double batCooldown = 0.0;
        double watchPondUntil = -1.0;
        double nextPondVisit = 14.0;
        QPointF roamTarget{};
        double seenFallLandAt = -10.0;
        double fallStartleAt = -10.0;
        float fallLookPitch = 0.0f;
        float movieWeight = 0.0f;
        float pondPitch = 0.0f;
        float playFightWeight = 0.0f;
        float wanted = -2.35f;
        double lastRoll = -2.0;
        double lastHappy = -2.0;
        int targetBallIdx = 0;
        int targetPondIdx = -1;
        bool atPond = false;
    };
    std::array<Slot, Motion::kMaxExtraCats> slotsArr{};
    double previous = -1.0;
    double nowT = 0.0;

    void reset() {
        previous = -1.0;
        nowT = 0.0;
        for (int i = 0; i < Motion::kMaxExtraCats; ++i)
            slotsArr[i] = Slot{};
    }

    ExtraFloorStep step(Motion &m, const QVariantMap &s, double t, QSize viewport) {
        ExtraFloorStep out{};
        double viewW = std::max(240.0, double(viewport.width()));
        double viewH = std::max(240.0, double(viewport.height()));
        const QVariantList extraList = s.value("extraCats").toList();
        struct Spec {
            int id;
            int listIdx;
            int preset;
            bool freeRoam;
            double sizePx;
        };
        std::vector<Spec> specs;
        for (int li = 0; li < extraList.size() && int(specs.size()) < Motion::kMaxExtraCats; ++li) {
            const QVariantMap entry = extraList[li].toMap();
            QString role = entry.value("role", QStringLiteral("roam")).toString();
            if (role == QStringLiteral("follow") || role == QStringLiteral("roam")) {
                specs.push_back({entry.value("id", li + 1).toInt(), li, entry.value("preset", 0).toInt(),
                                 role == QStringLiteral("roam"),
                                 std::clamp(entry.value("size", 56.0).toDouble(), 24.0, 140.0)});
            }
        }

        std::array<ExtraFloorCat, Motion::kMaxExtraCats> oldEC = m.extraFloorCats;
        std::array<Slot, Motion::kMaxExtraCats> oldSL = slotsArr;
        for (int i = 0; i < Motion::kMaxExtraCats; ++i) {
            m.extraFloorCats[i].active = false;
            slotsArr[i].id = -1;
        }
        if (specs.empty()) {
            previous = t;
            return out;
        }
        double dt = previous < 0.0 ? (1.0 / 60.0) : std::clamp(t - previous, .001, .04);
        previous = t;
        nowT = t;
        bool inMovie = s.value("movieMode").toBool() || m.fullscreenActive;
        bool yarnOn = s.value("yarn").toBool();
        double baseDist = std::max(0.0, s.value("distance", 40.0).toDouble());
        double idleTime = t - std::max({m.last, m.tap, m.roll, m.voice, m.typedAt});
        double sleepAfter = std::max(2.0, s.value("idle", 6.0).toDouble());

        for (size_t k = 0; k < specs.size(); ++k) {
            const auto &sp = specs[k];
            int idx = int(k);
            int matched = -1;
            for (int e = 0; e < Motion::kMaxExtraCats; ++e) {
                if (oldSL[e].id == sp.id && oldSL[e].hasPos) {
                    matched = e;
                    break;
                }
            }
            ExtraFloorCat &ec = m.extraFloorCats[idx];
            Slot &sl = slotsArr[idx];
            double ek = sp.sizePx / 64.0;
            auto clampPos = [&](QPointF p) {
                double padX = std::min(viewW * .5, std::max(28.0, 42.0 * ek));
                double padTop = std::min(viewH * .5, std::max(34.0, 62.0 * ek));
                double padBot = std::min(viewH * .5, std::max(20.0, 26.0 * ek));
                return QPointF(std::clamp(p.x(), padX, std::max(padX, viewW - padX)),
                               std::clamp(p.y(), padTop, std::max(padTop, viewH - padBot)));
            };
            if (matched >= 0) {
                ec = oldEC[matched];
                sl = oldSL[matched];
                ec.active = true;
                ec.id = sp.id;
                ec.extraIdx = sp.listIdx;
                ec.presetIdx = sp.preset;
                ec.freeRoam = sp.freeRoam;
                ec.sizePx = sp.sizePx;
            } else {
                ec = ExtraFloorCat{};
                ec.active = true;
                ec.id = sp.id;
                ec.extraIdx = sp.listIdx;
                ec.presetIdx = sp.preset;
                ec.freeRoam = sp.freeRoam;
                ec.sizePx = sp.sizePx;
                double ang = (idx % 2 == 0 ? 1.0 : -1.0) * (.8 + double(idx / 2) * .45);
                QPointF origin = m.ready ? m.pos : QPointF(viewW * .5, viewH * .5);
                ec.pos = clampPos(origin + QPointF(std::cos(ang) * 140.0, std::sin(ang) * 90.0));
                ec.heading = -2.35;
                sl = Slot{};
                sl.id = sp.id;
                sl.hasPos = true;
                sl.wanted = -2.35f;
                sl.a.heading = -2.35f;
                sl.roamTarget = clampPos(QPointF(randomRange(120.0, viewW - 120.0),
                                                 randomRange(140.0, viewH - 90.0)));
                sl.roamDur = randomRange(3.2, 5.8);
                sl.nextPondVisit = t + randomRange(8.0, 18.0);
                sl.targetBallIdx = idx % std::max(1, m.activeBalls());
            }

            QPointF goal = ec.pos;
            double stopDist = 14.0;
            bool watchingPondNow = false;
            if (inMovie) {
                double mx = std::max(38.0 * ek, 36.0);
                double mb = std::max(26.0 * ek, 24.0);
                goal = clampPos(QPointF(mx + (145.0 + double(idx) * 52.0) * ek, viewH - mb - 4.0 * ek));
                stopDist = 8.0;
                sl.atPond = false;
            } else if (!ec.freeRoam) {
                double fanAng = (idx % 2 == 0 ? 1.0 : -1.0) * (.65 + double(idx / 2) * .45);
                double fanGap = (baseDist + 24.0 + double(idx) * 10.0) * ek;
                goal = clampPos(m.pos + QPointF(std::cos(fanAng) * fanGap, std::sin(fanAng) * fanGap * .75));
                stopDist = 16.0;
                sl.atPond = false;
            } else {
                sl.batCooldown = std::max(0.0, sl.batCooldown - dt);
                sl.roamTimer += dt;
                int nBalls = m.activeBalls();
                if (yarnOn && nBalls > 0 && sl.targetBallIdx >= nBalls)
                    sl.targetBallIdx = 0;
                if (sl.atPond) {
                    if (!s.value("pondEnabled", true).toBool() || sl.targetPondIdx < 0 ||
                        sl.targetPondIdx >= Motion::kMaxPonds || !m.pondAt(sl.targetPondIdx).active ||
                        t >= sl.watchPondUntil) {
                        sl.atPond = false;
                        sl.roamTimer = 0.0;
                        sl.roamDur = randomRange(4.0, 6.5);
                        sl.nextPondVisit = t + randomRange(16.0, 28.0);
                        sl.roamTarget = clampPos(QPointF(randomRange(120.0, viewW - 120.0),
                                                         randomRange(140.0, viewH - 90.0)));
                    } else {
                        const KoiPond &pd = m.pondAt(sl.targetPondIdx);
                        double aRim = -1.2 + double(idx) * .75;
                        goal = clampPos(pd.pos + QPointF(std::cos(aRim) * (pd.rx * pd.scale * 1.54 + 22.0 * ek),
                                                         std::sin(aRim) * (pd.ry * pd.scale * 1.58 + 22.0 * ek)));
                        watchingPondNow = std::hypot(goal.x() - ec.pos.x(), goal.y() - ec.pos.y()) < 26.0;
                        stopDist = 12.0;
                    }
                } else if (yarnOn && nBalls > 0) {
                    QPointF bp = m.ballPos(sl.targetBallIdx);
                    double bz = m.ballHeight(sl.targetBallIdx);
                    bool ballGrab = m.ballGrabbed(sl.targetBallIdx);
                    if (!ballGrab && bz < 32.0) {
                        goal = clampPos(bp);
                        stopDist = 26.0 * ek + 10.0;
                        double dBall = std::hypot(bp.x() - ec.pos.x(), bp.y() - ec.pos.y());
                        if (dBall < stopDist + 8.0 && sl.batCooldown <= 0.0 && !out.batYarn) {
                            double ux = (bp.x() - ec.pos.x()) / std::max(1.0, dBall);
                            double uy = (bp.y() - ec.pos.y()) / std::max(1.0, dBall);
                            out.batYarn = true;
                            out.batBallIdx = sl.targetBallIdx;
                            out.batStyle = (randomRange(0, 1) < .35) ? 2 : 1;
                            out.batDir = QPointF(ux, uy);
                            sl.batCooldown = randomRange(1.6, 3.2);
                            sl.targetBallIdx = (sl.targetBallIdx + 1) % nBalls;
                        }
                    } else {
                        goal = sl.roamTarget;
                    }
                    if (sl.roamTimer >= sl.roamDur) {
                        sl.roamTimer = 0.0;
                        sl.roamDur = randomRange(4.0, 7.0);
                        int activePond = -1;
                        if (s.value("pondEnabled", true).toBool() && t >= sl.nextPondVisit) {
                            for (int pi = 0; pi < Motion::kMaxPonds; ++pi) {
                                if (m.pondAt(pi).active) {
                                    activePond = pi;
                                    break;
                                }
                            }
                        }
                        if (activePond >= 0 && randomRange(0, 1) < .45) {
                            sl.atPond = true;
                            sl.targetPondIdx = activePond;
                            sl.watchPondUntil = t + randomRange(8.0, 14.0);
                        } else {
                            sl.targetBallIdx = int(randomRange(0, double(nBalls))) % nBalls;
                            sl.roamTarget = clampPos(QPointF(randomRange(120.0, viewW - 120.0),
                                                             randomRange(140.0, viewH - 90.0)));
                        }
                    }
                } else {
                    goal = sl.roamTarget;
                    if (std::hypot(goal.x() - ec.pos.x(), goal.y() - ec.pos.y()) < 22.0 ||
                        sl.roamTimer >= sl.roamDur) {
                        sl.roamTimer = 0.0;
                        sl.roamDur = randomRange(4.0, 7.5);
                        sl.roamTarget = clampPos(QPointF(randomRange(120.0, viewW - 120.0),
                                                         randomRange(140.0, viewH - 90.0)));
                    }
                }
            }

            // Gentle separation from Cat #1, Companion, Buddy, and sibling extra floor cats.
            QPointF sep{};
            auto pushAway = [&](QPointF other, double minD) {
                double dx = ec.pos.x() - other.x();
                double dy = ec.pos.y() - other.y();
                double d = std::hypot(dx, dy);
                if (d > .5 && d < minD) {
                    double f = (minD - d) / minD;
                    sep += QPointF(dx / d, dy / d) * (f * 95.0);
                }
            };
            if (!inMovie) {
                if (m.catReady)
                    pushAway(m.catPos, 54.0 * ek);
                if (m.cat2Ready)
                    pushAway(m.cat2Pos, 54.0 * ek);
                if (m.buddyReady)
                    pushAway(m.buddyPos, 54.0 * ek);
                for (int j = 0; j < idx; ++j) {
                    if (m.extraFloorCats[j].active)
                        pushAway(m.extraFloorCats[j].pos, 52.0 * ek);
                }
            }

            bool pfActiveExtra = Player::isCatInPlayFight(m.playFight, 10 + idx);
            double pfVmax = 310.0, pfOmega = 4.4;
            bool pfLockFace = false;
            float pfFaceHeading = sl.wanted;
            if (!inMovie && pfActiveExtra) {
                Player::computePlayFightSteer(m, 10 + idx, ek, viewW, viewH, s, goal, pfVmax, pfOmega,
                                              pfLockFace, pfFaceHeading);
                stopDist = 8.0;
            }
            if (!inMovie)
                goal = Player::steerAroundPonds(m, s, ec.pos, goal, ek, viewW, viewH);

            double dx = goal.x() - ec.pos.x();
            double dy = goal.y() - ec.pos.y();
            double dist = std::hypot(dx, dy);
            QPointF err = (dist > stopDist) ? (goal - ec.pos) : QPointF();
            double omega = inMovie ? 5.2 : (pfActiveExtra ? pfOmega : (ec.freeRoam ? 4.4 : 6.2));
            double vmax = inMovie ? 480.0 : (pfActiveExtra ? pfVmax : (ec.freeRoam ? 310.0 : 880.0));
            QPointF acc = omega * omega * (err + (pfActiveExtra ? QPointF() : sep * .22)) - 2.0 * omega * ec.vel;
            double am = std::hypot(acc.x(), acc.y());
            if (am > 3400.0)
                acc *= 3400.0 / am;
            ec.vel += acc * dt;
            double spd = std::hypot(ec.vel.x(), ec.vel.y());
            if (spd > vmax) {
                ec.vel *= vmax / spd;
                spd = vmax;
            }
            if (dist <= stopDist && spd < 12.0 && sep.isNull()) {
                ec.vel = {};
                spd = 0.0;
            }
            ec.pos = clampPos(ec.pos + ec.vel * dt);
            if (!inMovie)
                ec.pos = clampPos(Player::avoidPonds(m, s, ec.pos, ek, viewW, viewH));
            sl.smoothSpeed += (spd - sl.smoothSpeed) * (1.0 - std::exp(-11.0 * dt));

            // Turn smoothly toward motion, pond, movie screen, or cursor.
            if (pfActiveExtra && pfLockFace)
                sl.wanted = pfFaceHeading;
            else if (inMovie && dist < 24.0)
                sl.wanted = -1.25f;
            else if (watchingPondNow && sl.targetPondIdx >= 0) {
                QPointF tp = m.pondAt(sl.targetPondIdx).pos;
                sl.wanted = float(std::atan2(-(tp.y() - ec.pos.y()) / .62, tp.x() - ec.pos.x()));
            } else if (sl.smoothSpeed > 22.0)
                sl.wanted = float(std::atan2(-ec.vel.y() / .62, ec.vel.x()));
            else if (!ec.freeRoam)
                sl.wanted = float(std::atan2(-(m.pos.y() - ec.pos.y()) / .62, m.pos.x() - ec.pos.x()));
            float turn = wrapAngle(sl.wanted - sl.a.heading);
            float stepAng = clamp(turn * float(1.0 - std::exp(-10.0 * dt)), -10.0f * float(dt),
                                  10.0f * float(dt));
            sl.a.heading = wrapAngle(sl.a.heading + stepAng);
            sl.a.turnRate += (stepAng / float(dt) - sl.a.turnRate) * float(1.0 - std::exp(-16.0 * dt));
            ec.heading = sl.a.heading;

            // Glance up & lightly startle if a top-shelf prop falls nearby.
            float targetFallPitch = 0.0f;
            if (!inMovie && m.lastFallAt >= 0.0 && t - m.lastFallAt < .85) {
                double dFall = std::hypot(m.lastFallPos.x() - ec.pos.x(), m.lastFallPos.y() - ec.pos.y());
                if (dFall < 480.0) {
                    double dyUp = ec.pos.y() - m.lastFallPos.y();
                    targetFallPitch = dyUp > 20.0 ? clamp(float(dyUp / 600.0), .08f, .36f) : 0.0f;
                    if (m.lastFallLanded && dFall < 340.0 && m.lastFallAt > sl.seenFallLandAt) {
                        sl.seenFallLandAt = m.lastFallAt;
                        sl.fallStartleAt = t;
                    }
                }
            }
            sl.fallLookPitch += (targetFallPitch - sl.fallLookPitch) * float(1.0 - std::exp(-9.0 * dt));
            sl.pondPitch += ((watchingPondNow ? -.32f : 0.0f) - sl.pondPitch) * float(1.0 - std::exp(-8.0 * dt));
            bool movieSeated = inMovie && dist < 18.0 && sl.smoothSpeed < 20.0;
            sl.movieWeight += ((movieSeated ? 1.0f : 0.0f) - sl.movieWeight) * float(1.0 - std::exp(-6.0 * dt));
            sl.playFightWeight += ((pfActiveExtra ? 1.0f : 0.0f) - sl.playFightWeight) *
                                  float(1.0 - std::exp(-(pfActiveExtra ? 10.0 : 9.0) * dt));

            // One-shot reactions (roll / happy) in follow mode.
            if (!inMovie && !ec.freeRoam && m.roll != sl.lastRoll && t - m.roll < .4) {
                sl.lastRoll = m.roll;
                sl.a.play(Act::roll, true);
            } else if (!inMovie && !ec.freeRoam && m.happy != sl.lastHappy && t - m.happy < .4) {
                sl.lastHappy = m.happy;
                sl.a.play(Act::purr, true);
            } else {
                double unit = sl.smoothSpeed / std::max(.35, ek);
                bool busy = (sl.a.act == Act::roll && sl.a.t < .65f) ||
                            (sl.a.act == Act::purr && sl.a.t < 1.2f);
                if (!busy) {
                    if (unit > 220.0)
                        sl.a.play(Act::run);
                    else if (unit > 26.0)
                        sl.a.play(Act::walk);
                    else if (inMovie)
                        sl.a.play(Act::sit);
                    else if (!ec.freeRoam && idleTime >= sleepAfter)
                        sl.a.play(Act::sleep);
                    else
                        sl.a.play(watchingPondNow ? Act::idle : Act::sit);
                }
                sl.a.gait = float(clamp(unit / 150.0, .7, 2.2));
            }
            sl.a.step(float(dt));
            if (sl.smoothSpeed > 4.0 || ec.freeRoam || inMovie || sl.movieWeight < .98f ||
                sl.fallLookPitch > .01f || (ec.bannerAt >= 0 && t - ec.bannerAt < 1.6) ||
                (ec.resizeAt >= 0 && t - ec.resizeAt < 1.2))
                out.active = true;
        }
        return out;
    }

    RigFrame buildLive(int idx, const Style &style, const Motion &m) {
        int i = std::clamp(idx, 0, Motion::kMaxExtraCats - 1);
        Slot &sl = slotsArr[i];
        Pose pose = sl.a.pose;
        EyeMode em = sl.a.eyes();
        if (sl.playFightWeight > .01f) {
            Player::applyPlayFightPose(m, 10 + i, nowT, pose, sl.playFightWeight, em);
            return Rig::Build(pose, style, sl.a.heading, em, -1, sl.a.time);
        }
        if (sl.movieWeight > .01f) {
            Pose mp = pose;
            mp.headPitch = .28f + .04f * sin(float(nowT) * .45f + float(i) * .6f);
            mp.headYaw = .12f * sin(float(nowT) * .48f + float(i));
            mp.tailSide = (i % 2 == 0 ? -.42f : .42f) + .16f * sin(float(nowT) * 1.05f + float(i));
            mp.tailUp = .20f;
            pose = Player::mixPose(pose, mp, sl.movieWeight);
        }
        if (std::abs(sl.pondPitch) > .005f)
            pose.headPitch += sl.pondPitch;
        if (sl.movieWeight < .2f && sl.fallLookPitch > .005f)
            pose.headPitch += sl.fallLookPitch;
        if (sl.movieWeight < .2f && sl.fallStartleAt >= 0 && nowT - sl.fallStartleAt < .45) {
            float arc = sin(PI * clamp01(float((nowT - sl.fallStartleAt) / .30)));
            pose.head.z += 2.6f * arc;
            pose.earBack = clamp(pose.earBack - .22f * arc, -.15f, 1.0f);
        }
        return Rig::Build(pose, style, sl.a.heading, em, -1, sl.a.time);
    }
};
thread_local ExtraFloorManager liveExtraFloor;
} // namespace cat

CatStep stepCat(Motion &m, const QVariantMap &style, double seconds, QSize viewport) {
    return cat::livePlayer.step(m, style, seconds, viewport);
}

BuddyStep stepCompanion(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                        int mainWrestleBallIdx, int buddyWrestleBallIdx) {
    return cat::liveCompanion.step(m, style, seconds, viewport, mainWrestleBallIdx, buddyWrestleBallIdx);
}

BuddyStep stepBuddy(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                    int mainWrestleBallIdx, int compWrestleBallIdx) {
    return cat::liveBuddy.step(m, style, seconds, viewport, mainWrestleBallIdx, compWrestleBallIdx);
}

ShelfStep stepShelf(Motion &m, const QVariantMap &style, double seconds, QSize viewport) {
    return cat::liveShelf.step(m, style, seconds, viewport);
}

ExtraFloorStep stepExtraFloorCats(Motion &m, const QVariantMap &style, double seconds, QSize viewport) {
    return cat::liveExtraFloor.step(m, style, seconds, viewport);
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
    cat::livePlayer.boundWeight = 0;
    cat::livePlayer.boundPhase = 0;
    cat::livePlayer.pounceWeight = 0;
    cat::livePlayer.pounceDuration = .24;
    cat::livePlayer.movieWeight = 0;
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
    cat::livePlayer.ballSessionTimer = 0;
    cat::livePlayer.ballSessionDur = 30.0;
    cat::livePlayer.pondWeight = 0;
    cat::livePlayer.pondLookYaw = 0;
    cat::livePlayer.dipPhase = 0;
    cat::livePlayer.dipBurstLeft = 0;
    cat::livePlayer.dipRight = false;
    cat::livePlayer.dipSplashFired = false;
    cat::livePlayer.hasLastPond = false;
    cat::livePlayer.lastPondPos = {};
    cat::livePlayer.pondStage = cat::Player::PondStage::approach;
    cat::livePlayer.targetPondIdx = 0;
    cat::livePlayer.targetPondSlot = 0;
    cat::livePlayer.pondStageT = 0;
    cat::livePlayer.lastPondScale = 1.0;
    cat::livePlayer.pondRestCooldown = 0;
    cat::livePlayer.pawShakePhase = 0.0f;
    cat::livePlayer.pawShaking = false;
    cat::livePlayer.pondApproachPos = {};
    cat::livePlayer.climbFrom = {};
    cat::livePlayer.climbTo = {};
    cat::livePlayer.seenThrowAt[0] = -10;
    cat::livePlayer.seenThrowAt[1] = -10;
    cat::livePlayer.isBallStalk = false;
    cat::livePlayer.fromRush = false;
    cat::livePlayer.stalkUseCover = false;
    cat::livePlayer.stalkCoverSpot = {};
    cat::livePlayer.stalkStepPhase = 0;
    cat::livePlayer.stalkCreepEnv = 0;
    cat::livePlayer.roamTarget = {};
    cat::livePlayer.pondPerch = {};
    cat::livePlayer.ballWrestleSide = 1.0f;
    cat::livePlayer.ballWrestleCatPos = {};
    cat::livePlayer.headPetting = false;
    cat::livePlayer.bellyPlaying = false;
    cat::livePlayer.playFightWeight = 0;
    cat::liveBuddy.playFightWeight = 0;
    cat::liveCompanion.playFightWeight = 0;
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
    cat::livePlayer.earFlickAt = -10;
    cat::livePlayer.earScratchAt = -10;
    cat::livePlayer.earScratchDur = .95;
    cat::livePlayer.subtleCooldown = 0;
    cat::livePlayer.earScratchSide = 1.0f;
    cat::livePlayer.subtleGlanceYaw = 0.0f;
    cat::livePlayer.fallLookPitch = 0.0f;
    cat::livePlayer.fallStartleAt = -10;
    cat::livePlayer.seenFallLandAt = -10;
    cat::livePlayer.hasMousePos = false;
    cat::livePlayer.cursorSpeed = 0;
    cat::liveCompanion.reset();
    cat::liveBuddy.reset();
    cat::liveShelf.reset();
    cat::liveExtraFloor.reset();
}

/** @brief Render with the original camera, bone blending, eye highlights and shadows. */
void renderRig(QPainter &p, const QVariantMap &s, const Motion &m, double t) {
    cat::Renderer &renderer = cat::sharedRenderer();
    cat::Style style(s);
    cat::RigFrame frame;
    if (m.ready) {
        frame = cat::livePlayer.buildLive(style, m);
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

/** @brief Render the companion cat with its contrasting coat. */
void renderCompanion(QPainter &p, const QVariantMap &s, const Motion &m, double) {
    cat::Renderer &renderer = cat::sharedRenderer();
    cat::Style style = cat::makeCompanionStyle(s);
    cat::RigFrame frame = cat::liveCompanion.buildLive(style, m);
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
}

/** @brief Render the second desk cat with its contrasting coat and 3D-projected round glasses. */
void renderBuddy(QPainter &p, const QVariantMap &s, const Motion &m, double) {
    cat::Renderer &renderer = cat::sharedRenderer();
    cat::Style style = cat::makeBuddyStyle(s);
    cat::RigFrame frame = cat::liveBuddy.buildLive(style, m);
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
    cat::drawGlasses(p, frame, m.movieActive ? 0.55f : (m.buddyAtDesk ? cat::liveBuddy.typeWeight : 0.0f));
}

/** @brief Render one top-shelf mischief cat sharing the single thread-local GL renderer. */
void renderShelfCat(QPainter &p, const QVariantMap &s, const Motion &m, int idx, double,
                    const QVariantMap &presetOverride) {
    if (idx < 0 || idx >= Motion::kMaxShelfCats || !m.shelfCats[idx].active)
        return;
    cat::Renderer &renderer = cat::sharedRenderer();
    cat::Style style = !presetOverride.isEmpty() ? cat::Style(presetOverride)
                                                 : cat::makeShelfCatStyle(m.shelfCats[idx].coatKind, s);
    cat::RigFrame frame = cat::liveShelf.buildLive(idx, style);
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
}

/** @brief Render one manually added floor cat and its transient mode/resize badge. */
void renderExtraFloorCat(QPainter &p, const QVariantMap &catStyle, const Motion &m, int idx, double t) {
    if (idx < 0 || idx >= Motion::kMaxExtraCats || !m.extraFloorCats[idx].active)
        return;
    const ExtraFloorCat &ec = m.extraFloorCats[idx];
    cat::Renderer &renderer = cat::sharedRenderer();
    cat::Style style(catStyle);
    cat::RigFrame frame = cat::liveExtraFloor.buildLive(idx, style, m);
    float scale = std::clamp(float(p.deviceTransform().m11() * .64), .5f, 4.f);
    auto image = renderer.render(frame, scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-120 * .64, -119 * .64, image.width() * .64 / scale, image.height() * .64 / scale),
                image);
    if (!m.movieActive && ec.bannerAt >= 0.0 && t - ec.bannerAt < 1.5) {
        drawFloatingBadge(p, QPointF(0, -46),
                          ec.bannerFree ? QStringLiteral("Free roam") : QStringLiteral("Follow mouse"),
                          ec.bannerFree ? QColor("#10b981") : QColor("#3b82f6"), 11);
    } else if (!m.movieActive && ec.resizeAt >= 0.0 && t - ec.resizeAt < 1.1) {
        drawFloatingBadge(p, QPointF(0, -46), QString::number(int(std::lround(ec.sizePx))) + " px",
                          QColor("#d97706"), 11);
    }
}
