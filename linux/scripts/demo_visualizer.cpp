#include "backend.h"
#include "draw.h"
#include "rig.h"
#include <QColor>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QRasterWindow>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

namespace {

constexpr int kStageW = 1920;
constexpr int kStageH = 1080;
constexpr double kFps = 60.0;
constexpr double kDt = 1.0 / kFps;
constexpr double kPi = 3.14159265358979323846;

enum class StageStyle {
    clean,
    selector,
    codeWindow,
    shelfWindow,
    compactShelf,
    cinema,
};

struct CursorRipple {
    QPointF pos{};
    double bornAt = -10.0;
    QColor color{};
    QString label{};
};

struct SceneMeta {
    int number = 1;
    const char *fileName = "";
    const char *title = "";
    const char *subtitle = "";
    double durationSec = 8.0;
    StageStyle stage = StageStyle::clean;
    const char *accentHex = "#F5B856";
};

constexpr SceneMeta kScenes[] = {
    {1, "clip_01_select_follow.mp4", "Select Any Cat & Follow Mouse",
     "Right-click mode switch • switch cat breeds live • scroll flips & hearts", 8.5, StageStyle::selector,
     "#F5B856"},
    {2, "clip_02_stalking.mp4", "Tiger Stalking: Box & Laser Lock",
     "Cardboard box tiptoe • laser reticle lock • butt-wiggle • leap-by-leap bounds", 11.5,
     StageStyle::clean, "#F472B6"},
    {3, "clip_03_roam_to_pond.mp4", "Free Roam to Koi Pond Play",
     "Plays with yarn first • trots over to pond • climbs stone rim & splashes koi", 10.5,
     StageStyle::clean, "#38BDF8"},
    {4, "clip_04_pet_belly.mp4", "Pet Head, Rub Belly & Play Hug",
     "2.05x macro close-up • directional lean • cursor locked in paws • pull to escape", 10.5,
     StageStyle::clean, "#F472B6"},
    {5, "clip_05_window_kick.mp4", "Top Window Cat Kicking Prop Down",
     "Zero-slip narrow catwalk • nudge • deliberate shove • gravity fall & startle", 10.5,
     StageStyle::shelfWindow, "#F5B856"},
    {6, "clip_06_desk_typing.mp4", "Desk Cat Typing & Gaze Tracking",
     "Live keystrokes synced to paws • ? / ! reactions • round glasses track cursor", 9.5,
     StageStyle::codeWindow, "#38BDF8"},
    {7, "clip_07_resize_movie.mp4", "Alt+Scroll Resize & Movie Mode",
     "Individually resize cats, props & pond • whole pack gathers with popcorn", 9.0,
     StageStyle::cinema, "#34D399"},
};
constexpr int kSceneCount = int(sizeof(kScenes) / sizeof(kScenes[0]));

struct SelectorPill {
    int presetIdx = 0;
    const char *label = "";
    const char *swatch = "#050505";
};

constexpr SelectorPill kSelectorPills[] = {
    {0, "Midnight", "#151518"},
    {1, "Marmalade", "#F08C2E"},
    {3, "Calico", "#FBF5EA"},
    {6, "Fox", "#E2642B"},
    {4, "Siamese", "#EFE2CC"},
};
constexpr int kSelectorCount = int(sizeof(kSelectorPills) / sizeof(kSelectorPills[0]));
constexpr double kSelectorY = 278.0;
constexpr double kSelectorPillW = 152.0;
constexpr double kSelectorPillH = 44.0;
constexpr double kSelectorGap = 14.0;

QPointF selectorPillCenter(int idx) {
    double totalW = kSelectorCount * kSelectorPillW + (kSelectorCount - 1) * kSelectorGap;
    double x0 = (double(kStageW) - totalW) * 0.5;
    return {x0 + idx * (kSelectorPillW + kSelectorGap) + kSelectorPillW * 0.5, kSelectorY};
}

constexpr const char *kTypingCmd = "sudo pet_cat --snacks=unlimited";
constexpr int kTypingCmdLen = 31;

double smooth01(double x) {
    double c = std::clamp(x, 0.0, 1.0);
    return c * c * (3.0 - 2.0 * c);
}

double lerp(double a, double b, double u) { return a + (b - a) * u; }

QPointF lerpPt(QPointF a, QPointF b, double u) { return {lerp(a.x(), b.x(), u), lerp(a.y(), b.y(), u)}; }

struct StudioCamera {
    QPointF focus{960.0, 540.0};
    double zoom = 1.0;
    QPointF targetFocus{960.0, 540.0};
    double targetZoom = 1.0;

    static QPointF clampFocus(QPointF f, double z) {
        double zz = std::max(1.0, z);
        double hw = double(kStageW) / (2.0 * zz);
        double hh = double(kStageH) / (2.0 * zz);
        return {std::clamp(f.x(), hw, double(kStageW) - hw),
                std::clamp(f.y(), hh, double(kStageH) - hh)};
    }

    void snap(QPointF f, double z) {
        zoom = targetZoom = std::max(1.0, z);
        focus = targetFocus = clampFocus(f, zoom);
    }

    void setTarget(QPointF f, double z) {
        targetZoom = std::max(1.0, z);
        targetFocus = clampFocus(f, targetZoom);
    }

    void update(double dt, double speed = 5.2) {
        double a = 1.0 - std::exp(-speed * dt);
        zoom += (targetZoom - zoom) * a;
        focus = clampFocus({lerp(focus.x(), targetFocus.x(), a), lerp(focus.y(), targetFocus.y(), a)}, zoom);
    }
};

double buddyScaleFor(const QVariantMap &s) {
    double sz = s.contains("buddySize") ? s.value("buddySize").toDouble() : s.value("size").toDouble() * .88;
    return sz / 64.0;
}

QPointF moviePopcornPosFor(const QVariantMap &s) {
    double k = std::max(.3, s.value("size").toDouble() / 64.0);
    bool compOn = s.value("companion", true).toBool();
    bool buddyOn = s.value("buddy", true).toBool();
    double bk = std::max(.3, buddyScaleFor(s));
    double unitS = buddyOn ? std::max(k, bk) : k;
    double seat1X = std::clamp(64.0 * k, 46.0 * k, kStageW - 46.0 * k);
    if (compOn && buddyOn)
        return QPointF(seat1X + 60.0 * unitS, double(kStageH) - std::max(18.0 * unitS, 16.0));
    return QPointF(seat1X + ((buddyOn || compOn) ? 33.0 : 30.0) * unitS,
                   double(kStageH) - std::max(24.0 * unitS, 20.0));
}

QFont uiFont(int px, int weight = QFont::DemiBold) {
    QFont f(QStringLiteral("Inter"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

void drawTopBar(QPainter &p, StageStyle style, double movieMix) {
    double barAlpha = (style == StageStyle::cinema) ? (1.0 - 0.72 * movieMix) : 1.0;
    if (barAlpha <= 0.05)
        return;
    p.save();
    p.setOpacity(barAlpha);
    p.fillRect(0, 0, kStageW, 38, QColor(18, 14, 28, 236));
    p.setPen(QPen(QColor(245, 184, 86, 72), 1.0));
    p.drawLine(0, 38, kStageW, 38);

    // Left workspace pills.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#F5B856"));
    p.drawRoundedRect(QRectF(18, 10, 30, 18), 9, 9);
    p.setBrush(QColor(255, 248, 238, 52));
    for (int i = 0; i < 3; ++i)
        p.drawEllipse(QPointF(62 + i * 18, 19), 4.5, 4.5);

    // Center clock notch.
    QRectF notch(kStageW * 0.425, 0, kStageW * 0.15, 36);
    QPainterPath np;
    np.moveTo(notch.left() - 10, 0);
    np.lineTo(notch.right() + 10, 0);
    np.lineTo(notch.right(), 34);
    np.quadTo(notch.right(), 38, notch.right() - 6, 38);
    np.lineTo(notch.left() + 6, 38);
    np.quadTo(notch.left(), 38, notch.left(), 34);
    np.closeSubpath();
    p.setBrush(QColor(32, 24, 48, 248));
    p.drawPath(np);
    p.setPen(QColor("#FFF8EE"));
    p.setFont(uiFont(14, QFont::DemiBold));
    p.drawText(notch, Qt::AlignCenter, QStringLiteral("04:20 PM  •  Mon 28 Dec"));

    // Right minimal status dots.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(52, 211, 153, 215));
    p.drawEllipse(QPointF(kStageW - 76, 19), 4.5, 4.5);
    p.setBrush(QColor(56, 189, 248, 215));
    p.drawEllipse(QPointF(kStageW - 56, 19), 4.5, 4.5);
    p.setBrush(QColor(245, 184, 86, 215));
    p.drawRoundedRect(QRectF(kStageW - 40, 11, 22, 16), 8, 8);
    p.restore();
}

void drawPhasePill(QPainter &p, const QString &text, const QColor &accent, bool topLeft) {
    if (text.isEmpty())
        return;
    p.save();
    p.setFont(uiFont(21, QFont::Bold));
    QFontMetrics fm(p.font());
    int tw = fm.horizontalAdvance(text);
    double w = tw + 64.0;
    double h = 48.0;
    QRectF rect = topLeft ? QRectF(36.0, 58.0, w, h)
                          : QRectF((double(kStageW) - w) * 0.5, 1000.0, w, h);

    // Subtle grounded shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 95));
    p.drawRoundedRect(rect.translated(0, 4), h * 0.5, h * 0.5);

    QLinearGradient fill(rect.topLeft(), rect.bottomLeft());
    fill.setColorAt(0.0, QColor(24, 19, 36, 236));
    fill.setColorAt(1.0, QColor(14, 11, 22, 232));
    p.setPen(QPen(accent, 2.0));
    p.setBrush(fill);
    p.drawRoundedRect(rect, h * 0.5, h * 0.5);

    p.setPen(Qt::NoPen);
    p.setBrush(accent);
    p.drawEllipse(QPointF(rect.left() + 24.0, rect.center().y()), 6.5, 6.5);

    p.setPen(QColor("#FFF8EE"));
    p.drawText(QRectF(rect.left() + 42.0, rect.top(), tw + 8.0, h), Qt::AlignLeft | Qt::AlignVCenter, text);
    p.restore();
}

void drawStageBackdrop(QPainter &p, StageStyle style, double t, double movieMix) {
    // Rich warm dusk-slate studio base (alpha=255 everywhere for bgra pipe) so
    // pure-black Midnight pops cleanly with zero white outline and minimal 8-bit banding.
    p.fillRect(0, 0, kStageW, kStageH, QColor("#241E33"));

    QRadialGradient bg(kStageW * (0.48 + 0.04 * std::sin(t * 0.25)),
                       kStageH * (0.34 + 0.03 * std::cos(t * 0.22)), kStageW * 0.80);
    bg.setColorAt(0.0, QColor("#54476F"));
    bg.setColorAt(0.45, QColor("#382F4D"));
    bg.setColorAt(1.0, QColor("#231D31"));
    p.fillRect(0, 0, kStageW, kStageH, bg);

    QRadialGradient warmGlow(kStageW * 0.82, kStageH * 0.22, 680.0);
    warmGlow.setColorAt(0.0, QColor(245, 184, 86, 44));
    warmGlow.setColorAt(1.0, QColor(245, 184, 86, 0));
    p.fillRect(0, 0, kStageW, kStageH, warmGlow);

    QRadialGradient coolGlow(kStageW * 0.16, kStageH * 0.78, 720.0);
    coolGlow.setColorAt(0.0, QColor(56, 189, 248, 36));
    coolGlow.setColorAt(1.0, QColor(56, 189, 248, 0));
    p.fillRect(0, 0, kStageW, kStageH, coolGlow);

    QRadialGradient duskFloor(kStageW * 0.50, kStageH * 0.88, 760.0);
    duskFloor.setColorAt(0.0, QColor(216, 142, 168, 30));
    duskFloor.setColorAt(1.0, QColor(216, 142, 168, 0));
    p.fillRect(0, 0, kStageW, kStageH, duskFloor);

    // Subtle crisp architectural dot grid.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 248, 238, 18));
    for (int y = 54; y < kStageH; y += 44) {
        for (int x = 22; x < kStageW; x += 44)
            p.drawEllipse(x, y, 2, 2);
    }

    if (style == StageStyle::codeWindow) {
        QRectF win(240, 140, 1440, 520);
        QPainterPath path;
        path.addRoundedRect(win, 20, 20);
        p.setPen(QPen(QColor(255, 248, 238, 42), 1.5));
        p.setBrush(QColor(44, 37, 62, 210));
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#F87171"));
        p.drawEllipse(QPointF(win.left() + 28, win.top() + 26), 6, 6);
        p.setBrush(QColor("#FBBF24"));
        p.drawEllipse(QPointF(win.left() + 50, win.top() + 26), 6, 6);
        p.setBrush(QColor("#34D399"));
        p.drawEllipse(QPointF(win.left() + 72, win.top() + 26), 6, 6);
        p.setBrush(QColor(255, 248, 238, 28));
        p.drawRoundedRect(QRectF(win.left() + 110, win.top() + 18, 220, 16), 8, 8);
        p.setPen(QPen(QColor(255, 248, 238, 26), 1.0));
        p.drawLine(QPointF(win.left(), win.top() + 52), QPointF(win.right(), win.top() + 52));
        // Soft subtle background code lines behind terminal widget
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 8; ++i) {
            double ry = win.top() + 88 + i * 48;
            p.setBrush(QColor(255, 248, 238, 16));
            p.drawRoundedRect(QRectF(win.left() + 46, ry, 180 + (i % 3) * 80, 12), 6, 6);
            p.drawRoundedRect(QRectF(win.right() - 280, ry, 160 + (i % 2) * 55, 12), 6, 6);
        }
    } else if (style == StageStyle::shelfWindow || style == StageStyle::compactShelf) {
        double topY = (style == StageStyle::shelfWindow) ? 285.0 : 170.0;
        double leftX = 110.0;
        double winW = kStageW - 220.0;
        double winH = (style == StageStyle::shelfWindow) ? 730.0 : 835.0;
        QRectF win(leftX, topY, winW, winH);
        QLinearGradient drop(0, topY, 0, topY + 34);
        drop.setColorAt(0.0, QColor(0, 0, 0, 95));
        drop.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(leftX, topY + 2, winW, 32), drop);

        QPainterPath path;
        path.addRoundedRect(win, 20, 20);
        p.setPen(QPen(QColor(245, 184, 86, 98), 2.0));
        p.setBrush(QColor(46, 39, 64, style == StageStyle::shelfWindow ? 205 : 138));
        p.drawPath(path);

        QLinearGradient rail(leftX, topY, leftX + winW, topY);
        rail.setColorAt(0.0, QColor(245, 184, 86, 55));
        rail.setColorAt(0.5, QColor(245, 184, 86, 215));
        rail.setColorAt(1.0, QColor(245, 184, 86, 55));
        p.setPen(Qt::NoPen);
        p.setBrush(rail);
        p.drawRoundedRect(QRectF(leftX + 14, topY - 1.5, winW - 28, 4.5), 2, 2);

        if (style == StageStyle::shelfWindow) {
            p.setBrush(QColor(255, 248, 238, 42));
            p.drawEllipse(QPointF(leftX + 30, topY + 28), 6, 6);
            p.drawEllipse(QPointF(leftX + 52, topY + 28), 6, 6);
            p.drawEllipse(QPointF(leftX + 74, topY + 28), 6, 6);
            p.setBrush(QColor(255, 248, 238, 20));
            p.drawRoundedRect(QRectF(leftX + 46, topY + 76, winW * 0.24, winH - 118), 14, 14);
            p.drawRoundedRect(QRectF(leftX + 72 + winW * 0.24, topY + 76, winW * 0.70, winH - 118), 14, 14);
        }
    } else if (style == StageStyle::cinema) {
        if (movieMix < 0.92) {
            double preAlpha = 1.0 - std::clamp(movieMix * 1.4, 0.0, 1.0);
            p.save();
            p.setOpacity(preAlpha);
            QRectF preWin(110, 170, kStageW - 220, 825);
            QPainterPath prePath;
            prePath.addRoundedRect(preWin, 20, 20);
            p.setPen(QPen(QColor(245, 184, 86, 85), 2.0));
            p.setBrush(QColor(46, 39, 64, 128));
            p.drawPath(prePath);
            QLinearGradient rail(preWin.left(), preWin.top(), preWin.right(), preWin.top());
            rail.setColorAt(0.0, QColor(245, 184, 86, 50));
            rail.setColorAt(0.5, QColor(245, 184, 86, 190));
            rail.setColorAt(1.0, QColor(245, 184, 86, 50));
            p.setPen(Qt::NoPen);
            p.setBrush(rail);
            p.drawRoundedRect(QRectF(preWin.left() + 14, preWin.top() - 1.5, preWin.width() - 28, 4.0), 2, 2);
            p.restore();
        }
        if (movieMix > 0.01) {
            p.fillRect(0, 0, kStageW, kStageH, QColor(14, 10, 22, int(130 * movieMix)));
            QRectF scr(320, 108, 1440, 810);
            QRadialGradient aura(220.0, 960.0, 620.0);
            aura.setColorAt(0.0, QColor(245, 192, 130, int(72 * movieMix)));
            aura.setColorAt(1.0, QColor(0, 0, 0, 0));
            p.fillRect(0, 0, kStageW, kStageH, aura);
            QRadialGradient auraCenter(scr.center().x(), scr.center().y() + 60, 920.0);
            auraCenter.setColorAt(0.0, QColor(245, 166, 92, int(74 * movieMix)));
            auraCenter.setColorAt(0.55, QColor(214, 92, 138, int(36 * movieMix)));
            auraCenter.setColorAt(1.0, QColor(0, 0, 0, 0));
            p.fillRect(0, 0, kStageW, kStageH, auraCenter);

            QPainterPath sp;
            sp.addRoundedRect(scr, 24, 24);
            QLinearGradient movieGrad(scr.topLeft(), scr.bottomRight());
            movieGrad.setColorAt(0.0, QColor(42, 24, 62, int(248 * movieMix)));
            movieGrad.setColorAt(0.45, QColor(126, 58, 92, int(245 * movieMix)));
            movieGrad.setColorAt(0.78, QColor(235, 142, 84, int(240 * movieMix)));
            movieGrad.setColorAt(1.0, QColor(250, 204, 128, int(235 * movieMix)));
            p.setPen(QPen(QColor(255, 224, 165, int(130 * movieMix)), 2.5));
            p.setBrush(movieGrad);
            p.drawPath(sp);

            p.save();
            p.setClipPath(sp);
            double sunY = scr.top() + 365 + std::sin(t * 0.7) * 6.0;
            QRadialGradient sun(scr.left() + 940, sunY, 175.0);
            sun.setColorAt(0.0, QColor(255, 245, 214, int(250 * movieMix)));
            sun.setColorAt(0.55, QColor(255, 198, 120, int(190 * movieMix)));
            sun.setColorAt(1.0, QColor(255, 160, 96, 0));
            p.fillRect(scr, sun);

            QPainterPath hill1;
            hill1.moveTo(scr.left(), scr.bottom());
            hill1.lineTo(scr.left(), scr.bottom() - 250);
            hill1.cubicTo(scr.left() + 360, scr.bottom() - 340, scr.left() + 760, scr.bottom() - 180,
                          scr.right(), scr.bottom() - 270);
            hill1.lineTo(scr.right(), scr.bottom());
            hill1.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(54, 24, 58, int(195 * movieMix)));
            p.drawPath(hill1);

            QPainterPath hill2;
            hill2.moveTo(scr.left(), scr.bottom());
            hill2.lineTo(scr.left(), scr.bottom() - 150);
            hill2.cubicTo(scr.left() + 480, scr.bottom() - 210, scr.left() + 1020, scr.bottom() - 95,
                          scr.right(), scr.bottom() - 165);
            hill2.lineTo(scr.right(), scr.bottom());
            hill2.closeSubpath();
            p.setBrush(QColor(24, 14, 34, int(235 * movieMix)));
            p.drawPath(hill2);

            p.setBrush(QColor(255, 248, 238, int(170 * movieMix)));
            for (int i = 0; i < 18; ++i) {
                double sx = scr.left() + 80 + ((i * 197) % 1280);
                double sy = scr.top() + 52 + ((i * 89) % 240);
                double sr = 1.6 + 0.9 * std::sin(t * 2.2 + i * 1.1);
                p.drawEllipse(QPointF(sx, sy), sr, sr);
            }

            double pbY = scr.bottom() - 30;
            p.setBrush(QColor(255, 248, 238, int(55 * movieMix)));
            p.drawRoundedRect(QRectF(scr.left() + 44, pbY, scr.width() - 88, 5), 2.5, 2.5);
            double prog = std::clamp((t - 4.7) / 4.2, 0.0, 1.0);
            p.setBrush(QColor(245, 184, 86, int(230 * movieMix)));
            p.drawRoundedRect(QRectF(scr.left() + 44, pbY, (scr.width() - 88) * prog, 5), 2.5, 2.5);
            p.restore();
        }
    }
}

void drawSelectorBar(QPainter &p, int activePresetIdx, double pulseAmt) {
    double totalW = kSelectorCount * kSelectorPillW + (kSelectorCount - 1) * kSelectorGap + 24.0;
    QRectF bar((double(kStageW) - totalW) * 0.5, kSelectorY - 34.0, totalW, 68.0);
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 80));
    p.drawRoundedRect(bar.translated(0, 4), 22, 22);
    p.setPen(QPen(QColor(245, 184, 86, 86), 1.6));
    p.setBrush(QColor(20, 16, 30, 228));
    p.drawRoundedRect(bar, 22, 22);

    p.setFont(uiFont(16, QFont::Bold));
    for (int i = 0; i < kSelectorCount; ++i) {
        const auto &pill = kSelectorPills[i];
        QPointF ctr = selectorPillCenter(i);
        bool selected = (pill.presetIdx == activePresetIdx);
        QRectF r(ctr.x() - kSelectorPillW * 0.5, ctr.y() - kSelectorPillH * 0.5, kSelectorPillW,
                 kSelectorPillH);
        if (selected) {
            p.setPen(QPen(QColor("#F5B856"), 2.2 + pulseAmt * 1.4));
            p.setBrush(QColor(245, 184, 86, 46));
        } else {
            p.setPen(QPen(QColor(255, 248, 238, 34), 1.2));
            p.setBrush(QColor(255, 248, 238, 12));
        }
        p.drawRoundedRect(r, 14, 14);
        p.setPen(QPen(QColor(255, 248, 238, 95), 1.2));
        p.setBrush(QColor(pill.swatch));
        p.drawEllipse(QPointF(r.left() + 22, r.center().y()), 8.5, 8.5);
        p.setPen(selected ? QColor("#FFF8EE") : QColor(255, 248, 238, 195));
        p.drawText(QRectF(r.left() + 36, r.top(), r.width() - 42, r.height()),
                   Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(pill.label));
    }
    p.restore();
}

void drawTypingTerminal(QPainter &p, int typedChars, bool typedQ, bool typedBang, double keyPulse,
                        const QString &activeKey, double t) {
    QRectF box(740, 326, 620, 206);
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 95));
    p.drawRoundedRect(box.translated(0, 5), 16, 16);

    p.setPen(QPen(QColor(56, 189, 248, 120), 1.8));
    p.setBrush(QColor(18, 14, 28, 238));
    p.drawRoundedRect(box, 16, 16);

    // Header
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#F87171"));
    p.drawEllipse(QPointF(box.left() + 22, box.top() + 21), 5.5, 5.5);
    p.setBrush(QColor("#FBBF24"));
    p.drawEllipse(QPointF(box.left() + 40, box.top() + 21), 5.5, 5.5);
    p.setBrush(QColor("#34D399"));
    p.drawEllipse(QPointF(box.left() + 58, box.top() + 21), 5.5, 5.5);
    p.setFont(uiFont(13, QFont::Medium));
    p.setPen(QColor(255, 248, 238, 140));
    p.drawText(QRectF(box.left() + 80, box.top() + 8, 320, 26), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("~/cat-cursor — live keyboard feed"));
    p.setPen(QPen(QColor(255, 248, 238, 22), 1.0));
    p.drawLine(QPointF(box.left(), box.top() + 40), QPointF(box.right(), box.top() + 40));

    // Command prompt text
    QFont mono(QStringLiteral("DejaVu Sans Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(22);
    mono.setWeight(QFont::Bold);
    p.setFont(mono);
    QFontMetrics fm(mono);

    double px = box.left() + 26;
    double py = box.top() + 92;
    p.setPen(QColor("#34D399"));
    p.drawText(QPointF(px, py), QStringLiteral("❯ "));
    px += fm.horizontalAdvance(QStringLiteral("❯ "));

    QString typedStr = QString::fromLatin1(kTypingCmd).left(std::clamp(typedChars, 0, kTypingCmdLen));
    p.setPen(QColor("#FFF8EE"));
    p.drawText(QPointF(px, py), typedStr);
    px += fm.horizontalAdvance(typedStr);

    if (typedQ) {
        p.setPen(QColor("#38BDF8"));
        p.drawText(QPointF(px, py), QStringLiteral(" ?"));
        px += fm.horizontalAdvance(QStringLiteral(" ?"));
    }
    if (typedBang) {
        p.setPen(QColor("#F472B6"));
        p.drawText(QPointF(px, py), QStringLiteral(" !"));
        px += fm.horizontalAdvance(QStringLiteral(" !"));
    }

    // Blinking terminal caret
    if (std::fmod(t * 2.4, 1.0) < 0.58 || keyPulse > 0.25) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#F5B856"));
        p.drawRoundedRect(QRectF(px + 4, py - 21, 11, 26), 2, 2);
    }

    // Glowing Keycap Strip along bottom of terminal
    static const char *kRow[] = {"S", "U", "D", "O", "P", "E", "T", "C", "A", "?", "!"};
    double ky = box.bottom() - 56;
    double kx = box.left() + 26;
    p.setFont(uiFont(14, QFont::Bold));
    for (int i = 0; i < 11; ++i) {
        QString kl = QString::fromLatin1(kRow[i]);
        bool hit = (kl == activeKey.toUpper()) && keyPulse > 0.12;
        double lift = hit ? -4.0 * keyPulse : 0.0;
        QRectF kr(kx + i * 52, ky + lift, 42, 34);
        if (hit) {
            QColor glow = (kl == "?") ? QColor("#38BDF8") : (kl == "!" ? QColor("#F472B6") : QColor("#F5B856"));
            p.setPen(QPen(glow, 2.0));
            p.setBrush(glow);
            p.drawRoundedRect(kr, 7, 7);
            p.setPen(QColor("#171222"));
        } else {
            p.setPen(QPen(QColor(255, 248, 238, 42), 1.2));
            p.setBrush(QColor(255, 248, 238, 16));
            p.drawRoundedRect(kr, 7, 7);
            p.setPen(QColor(255, 248, 238, 175));
        }
        p.drawText(kr, Qt::AlignCenter, kl);
    }
    p.restore();
}

void drawDemoCursor(QPainter &p, QPointF pos, const std::vector<CursorRipple> &ripples, double t,
                    bool showArrow, double invZoomScale) {
    for (const auto &r : ripples) {
        double age = t - r.bornAt;
        if (age < 0.0 || age > 0.95)
            continue;
        double u = std::clamp(age / 0.55, 0.0, 1.0);
        double rad = (10.0 + u * 42.0) * invZoomScale;
        QColor ring = r.color;
        ring.setAlphaF((1.0 - u) * 0.88);
        p.setPen(QPen(ring, 2.8 * invZoomScale));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r.pos, rad, rad);

        if (!r.label.isEmpty() && age < 0.90) {
            double alpha = age < 0.12 ? (age / 0.12) : std::clamp((0.90 - age) / 0.30, 0.0, 1.0);
            p.save();
            p.translate(r.pos.x() + 20.0 * invZoomScale, r.pos.y() - (32.0 + age * 14.0) * invZoomScale);
            p.scale(invZoomScale, invZoomScale);
            p.setOpacity(alpha);
            p.setFont(uiFont(14, QFont::Bold));
            QFontMetrics fm(p.font());
            int tw = fm.horizontalAdvance(r.label);
            QRectF pill(0, -14, tw + 24, 28);
            p.setPen(QPen(r.color, 1.6));
            p.setBrush(QColor(18, 14, 28, 232));
            p.drawRoundedRect(pill, 14, 14);
            p.setPen(QColor("#FFF8EE"));
            p.drawText(pill, Qt::AlignCenter, r.label);
            p.restore();
        }
    }

    if (!showArrow)
        return;

    p.save();
    p.translate(pos);
    p.scale(invZoomScale, invZoomScale);
    QPainterPath arrow;
    arrow.moveTo(0, 0);
    arrow.lineTo(0, 26);
    arrow.lineTo(6.8, 19.8);
    arrow.lineTo(12.2, 29.6);
    arrow.lineTo(15.8, 27.6);
    arrow.lineTo(10.6, 18.0);
    arrow.lineTo(19.4, 18.0);
    arrow.closeSubpath();

    p.translate(1.5, 2.5);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 95));
    p.drawPath(arrow);
    p.translate(-1.5, -2.5);

    p.setPen(QPen(QColor("#FFF8EE"), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(QColor("#14101E"));
    p.drawPath(arrow);
    p.restore();
}

void drawWorld(QPainter &p, const Motion &motion, const QVariantMap &s, const Backend &backend, double frame) {
    bool inMovie = s.value("movieMode").toBool() || motion.fullscreenActive;
    bool yarnOn = s.value("yarn").toBool();
    bool compOn = s.value("companion", true).toBool() && motion.cat2Ready;
    bool buddyOn = s.value("buddy", true).toBool() && motion.buddyReady;
    double scale = s.value("size").toDouble() / 64.0;
    double cScale = std::clamp(s.value("companionSize", s.value("size", 64.0)).toDouble(), 24.0, 140.0) / 64.0;
    double bScale = buddyScaleFor(s);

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
                             p.translate(motion.buddyPos.x(), motion.buddyPos.y() - 43.0 * .64 * bScale);
                             p.scale(bScale, bScale);
                             renderBuddy(p, s, motion, frame);
                             p.restore();
                         }});
    }
    if (compOn) {
        items.push_back({motion.cat2Pos.y(), 2, [&] {
                             p.save();
                             p.translate(motion.cat2Pos.x(), motion.cat2Pos.y() - 43.0 * .64 * cScale);
                             p.scale(cScale, cScale);
                             drawCompanion(p, s, motion, frame);
                             p.restore();
                         }});
    }
    for (int ei = 0; ei < Motion::kMaxExtraCats; ++ei) {
        if (!motion.extraFloorCats[ei].active)
            continue;
        double ek = motion.extraFloorCats[ei].sizePx / 64.0;
        QVariantMap estyle = backend.styleForPreset(motion.extraFloorCats[ei].presetIdx);
        items.push_back({motion.extraFloorCats[ei].pos.y(), 2, [&, ei, ek, estyle] {
                             p.save();
                             p.translate(motion.extraFloorCats[ei].pos.x(),
                                         motion.extraFloorCats[ei].pos.y() - 43.0 * .64 * ek);
                             p.scale(ek, ek);
                             renderExtraFloorCat(p, estyle, motion, ei, frame);
                             p.restore();
                         }});
    }
    if (motion.catReady) {
        items.push_back({motion.catPos.y(), 2, [&] {
                             p.save();
                             p.translate(motion.catPos.x(), motion.catPos.y() - 43.0 * .64 * scale);
                             p.scale(scale, scale);
                             drawPet(p, s, motion, frame);
                             p.restore();
                         }});
    }
    if (inMovie) {
        double popScale = buddyOn ? std::max(scale, bScale) : scale;
        QPointF popPos = moviePopcornPosFor(s);
        QPointF seat1(std::clamp(64.0 * scale, 46.0 * scale, kStageW - 46.0 * scale),
                      double(kStageH) - 34.0 * scale);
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
            int resPct = (motion.pondResizeIdx == pi && frame - motion.pondResizeAt < 1.1) ? motion.pondResizePct : 0;
            items.push_back({pd.pos.y() - pd.ry * pd.scale - 30.0, -1,
                             [&, pi] { drawKoiPond(p, motion.pondAt(pi), frame); }});
            items.push_back({pd.pos.y() + pd.ry * pd.scale * 1.18 + 14.0, 4,
                             [&, pi, resPct] { drawKoiPondSplashes(p, motion.pondAt(pi), frame, false, resPct); }});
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
            QVariantMap pOverride = sc.presetIdx >= 0 ? backend.styleForPreset(sc.presetIdx) : QVariantMap{};
            items.push_back({sc.pos.y(), 1, [&, i, sk, pOverride] {
                                 p.save();
                                 p.translate(motion.shelfCats[i].pos.x(),
                                             motion.shelfCats[i].pos.y() - 43.0 * .64 * sk);
                                 p.scale(sk, sk);
                                 renderShelfCat(p, s, motion, i, frame, pOverride);
                                 p.restore();
                             }});
            if (sc.resizeAt >= 0 && frame - sc.resizeAt < 1.1) {
                QPointF badgePos(sc.pos.x(), sc.pos.y() + 18.0);
                QString txt = QString::number(int(std::lround(sc.sizePx))) + " px";
                items.push_back({1e9 + 10.0, 9, [&, badgePos, txt] {
                                     drawFloatingBadge(p, badgePos, txt, QColor("#d97706"), 13);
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
            QPointF badgePos(motion.shelfPropResizePos.x(), motion.shelfPropResizePos.y() + 18.0);
            QString txt = QString::number(motion.shelfPropResizePct) + "%";
            items.push_back({1e9 + 11.0, 9, [&, badgePos, txt] {
                                 drawFloatingBadge(p, badgePos, txt, QColor("#d97706"), 13);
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
}

struct Telemetry {
    int presetSwitches = 0;
    int compFollowSwitch = 0;
    int boxFrames = 0;
    int act1BoundFrames = 0;
    int laserFrames = 0;
    int act2BoundFrames = 0;
    int roamFrames = 0;
    int pondFramesMain = 0;
    int pondFramesComp = 0;
    int headPetFrames = 0;
    int bellyFrames = 0;
    int shelfNudges = 0;
    int shelfShoves = 0;
    int shelfBounces = 0;
    int typedKeyCount = 0;
    int movieFrames = 0;
};

class DemoPlayer {
  public:
    DemoPlayer() { backend.choose(0); }

    int sceneIndex() const { return currentIdx; }
    double sceneTime() const { return t; }
    const SceneMeta &meta() const { return kScenes[currentIdx]; }
    const Telemetry &telemetry() const { return stats; }

    void applyPresetCoat(int presetIdx) {
        QVariantMap coat = backend.styleForPreset(presetIdx);
        for (const char *key : {"name", "animal", "pattern", "fur", "fur2", "eye", "pupil", "inner",
                                "outline", "accessory", "accessoryColor", "hero", "accent", "word", "head",
                                "ears", "tail", "chub", "fluff", "pupilSize", "eyeSize", "nose"}) {
            if (coat.contains(QLatin1String(key)))
                s[QLatin1String(key)] = coat.value(QLatin1String(key));
        }
        s["whiteOutline"] = false;
        activePresetIdx = presetIdx;
        presetPulseAt = t;
        stats.presetSwitches++;
    }

    void initStalkAct2(double nowT) {
        act2Started = true;
        ballThrew = false;
        resetCatTiming();
        motion = Motion{};
        s["size"] = 110.0;
        s["companion"] = true;
        s["companionSize"] = 116.0;
        s["companionFreeRoam"] = true;
        s["freeRoam"] = false;
        s["yarn"] = true;
        s["pondEnabled"] = false;
        s["buddy"] = false;
        s["shelfCats"] = false;
        motion.catPos = {60, 60};
        motion.catReady = true;
        motion.cat2Pos = {1450, 625};
        motion.cat2Ready = true;
        motion.ball = {60, 60};
        motion.ballZ = 0.0;
        motion.ball2.pos = {1240, 585};
        motion.ball2.z = 16.0;
        motion.ball2.vz = 0.0;
        motion.ball2.speed = {};
        motion.ball2.style = 1;
        motion.ball2Ready = true;
        motion.demoForceStalkKind[2] = 5; // Red Tactical Laser Reticle
        motion.demoStalkDur = 2.55;
        motion.demoTargetBall[2] = 1;
        motion.move({1225, 575}, nowT);
        lastCursor = motion.pos;
        hasLastCursor = true;
        cam.snap({1120, 610}, 1.48);
    }

    void loadScene(int idx) {
        currentIdx = std::clamp(idx, 0, kSceneCount - 1);
        t = 0.0;
        rng.seed(20261229u + uint32_t(currentIdx * 131));
        resetCatTiming();
        motion = Motion{};
        ripples.clear();
        stats = Telemetry{};
        lastCursor = {};
        hasLastCursor = false;
        movieMix = 0.0;
        fadeOverlay = 0.0;
        showCursor = true;
        ballThrew = false;
        act2Started = false;
        firedA = firedB = firedC = firedD = firedE = false;
        lastTypeAt = -10.0;
        shelfPropsPlaced = false;
        mugPoofedAt = -10.0;
        movieTriggered = false;
        activePresetIdx = 0;
        presetPulseAt = -10.0;
        typedChars = 0;
        typedQ = false;
        typedBang = false;
        activeKey.clear();
        phaseText.clear();
        phaseAccent = QColor(meta().accentHex);
        lastCatStep = {};
        lastCompStep = {};

        backend.choose(0);
        backend.set("whiteOutline", false);
        backend.set("replace", false);
        s = backend.data();
        s["distance"] = 44.0;
        s["idle"] = 60.0;
        s["movieMode"] = false;
        s["shelfCats"] = false;
        s["pondEnabled"] = false;
        s["pondCount"] = 1;
        s["companion"] = false;
        s["companionFreeRoam"] = false;
        s["buddy"] = false;
        s["buddyMode"] = 0;
        s["buddyPlay"] = false;
        s["yarn"] = false;
        s["freeRoam"] = false;
        s["extraCats"] = QVariantList{};
        s["shelfPropSize"] = 100;

        switch (currentIdx) {
        case 0: // Select Any Cat & Follow Mouse
            s["size"] = 116.0;
            s["companion"] = true;
            s["companionSize"] = 112.0;
            s["companionFreeRoam"] = true;
            s["freeRoam"] = false;
            s["yarn"] = true;
            motion.catPos = {640, 650};
            motion.catReady = true;
            motion.cat2Pos = {1080, 680};
            motion.cat2Ready = true;
            motion.ball = {1270, 685};
            motion.ball2Ready = false;
            motion.move({720, 640}, 0.0);
            cam.snap({940, 560}, 1.38);
            phaseText = QStringLiteral("Right-Click Any Cat → Switch to Follow Mouse");
            break;

        case 1: // Detailed Tiger Stalking (Act 1: Cardboard Box, Act 2: Laser Lock)
            s["size"] = 116.0;
            s["freeRoam"] = true;
            s["yarn"] = true;
            motion.catPos = {390, 610};
            motion.catReady = true;
            motion.ball = {570, 565};
            motion.ballZ = 18.0;
            motion.ball2Ready = false;
            motion.demoForceStalkKind[0] = 4; // Cardboard Box
            motion.demoStalkDur = 2.95;
            motion.demoTargetBall[0] = 0;
            motion.move({560, 555}, 0.0);
            cam.snap({720, 585}, 1.56);
            phaseText = QStringLiteral("Act 1 • Throwing Yarn Ball Far Away...");
            break;

        case 2: // Free Roam -> Go Play in Koi Pond
            s["size"] = 110.0;
            s["companion"] = true;
            s["companionSize"] = 108.0;
            s["freeRoam"] = true;
            s["companionFreeRoam"] = true;
            s["yarn"] = true;
            s["pondEnabled"] = true;
            s["pondCount"] = 1;
            s["pondSize"] = 165.0;
            s["pondX"] = 64.0;
            s["pondY"] = 60.0;
            motion.pond.persistent = true;
            motion.pond.spawn({kStageW * 0.64, kStageH * 0.60}, 0.0, 1.65);
            motion.catPos = {430, 630};
            motion.catReady = true;
            motion.cat2Pos = {735, 710};
            motion.cat2Ready = true;
            motion.ball = {595, 650};
            motion.ballZ = 16.0;
            motion.speed = {180.0, -45.0};
            motion.ballVz = 155.0;
            motion.ballThrownAt = 0.05;
            motion.ball2Ready = false;
            motion.demoForcePond[0] = false;
            motion.demoForcePond[2] = false;
            motion.move({560, 580}, 0.0);
            cam.snap({870, 635}, 1.24);
            phaseText = QStringLiteral("Free Roam • Chasing & Batting Yarn Ball");
            break;

        case 3: // 2.05x Macro Close-Up: Pet Head, Rub Belly & Play Hug
            s["size"] = 118.0;
            s["distance"] = 40.0;
            motion.catPos = {820, 620};
            motion.catReady = true;
            motion.move({960, 620}, 0.0);
            cam.snap({910, 592}, 2.05);
            phaseText = QStringLiteral("Greeting Pointer...");
            break;

        case 4: // 2.0x Dynamic Tracking: Top Window Cat Kicking Prop Down
            s["size"] = 112.0;
            s["shelfCats"] = true;
            s["shelfCatCount"] = 3;
            s["shelfY"] = 285.0;
            s["shelfSize"] = 86.0;
            s["shelfSize0"] = 86.0;
            s["shelfSize1"] = 86.0;
            s["shelfSize2"] = 86.0;
            s["shelfPropSize"] = 160.0;
            motion.catPos = {760, 955};
            motion.catReady = true;
            motion.move({940, 740}, 0.0);
            showCursor = false;
            cam.snap({640, 305}, 1.92);
            phaseText = QStringLiteral("4-Beat Zero-Slip Catwalk on Window Edge");
            break;

        case 5: // 1.95x Macro Close-Up: Desk Cat Typing, ? / ! & Gaze Tracking
            s["size"] = 104.0;
            s["buddy"] = true;
            s["buddyMode"] = 0;
            s["buddySize"] = 136.0;
            s["buddyX"] = 62.0;
            s["buddyY"] = 73.0;
            motion.catPos = {855, 788};
            motion.catReady = true;
            motion.buddyDesk = {kStageW * 0.62, kStageH * 0.73};
            motion.buddyPos = motion.buddyDesk;
            motion.buddyReady = true;
            motion.buddyAtDesk = true;
            motion.move({860, 610}, 0.0);
            cam.snap({1050, 580}, 1.72);
            phaseText = QStringLiteral("Live Typing • Desk Cat Imitates Every Keystroke");
            break;

        case 6: { // Alt+Scroll Resize & Cozy Movie Mode
            s["size"] = 68.0;
            s["companion"] = true;
            s["companionSize"] = 96.0;
            s["freeRoam"] = true;
            s["companionFreeRoam"] = true;
            s["buddy"] = true;
            s["buddyMode"] = 0;
            s["buddySize"] = 104.0;
            s["buddyX"] = 83.0;
            s["buddyY"] = 82.0;
            s["yarn"] = false;
            s["pondEnabled"] = true;
            s["pondCount"] = 1;
            s["pondSize"] = 95.0;
            s["pondX"] = 19.0;
            s["pondY"] = 76.0;
            s["shelfCats"] = true;
            s["shelfCatCount"] = 1;
            s["shelfY"] = 170.0;
            s["shelfSize0"] = 58.0;
            s["shelfPropSize"] = 100.0;
            QVariantList extras;
            extras.append(QVariantMap{{"id", 1}, {"preset", 6}, {"role", QStringLiteral("roam")}, {"size", 88}});
            extras.append(QVariantMap{{"id", 2}, {"preset", 1}, {"role", QStringLiteral("roam")}, {"size", 82}});
            extras.append(QVariantMap{{"id", 3}, {"preset", 3}, {"role", QStringLiteral("shelf")}, {"size", 62}});
            s["extraCats"] = extras;
            motion.pond.persistent = true;
            motion.pond.spawn({kStageW * 0.19, kStageH * 0.76}, 0.0, 0.95);
            motion.catPos = {740, 620};
            motion.catReady = true;
            motion.cat2Pos = {1180, 635};
            motion.cat2Ready = true;
            motion.buddyDesk = {kStageW * 0.83, kStageH * 0.82};
            motion.buddyPos = motion.buddyDesk;
            motion.buddyReady = true;
            motion.buddyAtDesk = true;
            motion.move({740, 560}, 0.0);
            cam.snap({940, 560}, 1.18);
            phaseText = QStringLiteral("Alt + Scroll • Individually Resize Any Cat, Prop or Pond");
            break;
        }
        }
        lastCursor = motion.pos;
        hasLastCursor = true;
    }

    void addRipple(QPointF pos, const QColor &color, const QString &label = {}) {
        ripples.push_back({pos, t, color, label});
    }

    void applySceneChoreography(double nextT, double dt, bool &allowTug) {
        allowTug = true;
        QPointF wantPos = motion.pos;
        double overrideHandSpd = -1.0;

        switch (currentIdx) {
        case 0: { // Select Any Cat & Follow Mouse
            if (nextT < 0.75) {
                wantPos = lerpPt({720, 640}, motion.cat2Pos + QPointF(0, -30), smooth01(nextT / 0.75));
            } else if (nextT < 2.35) {
                if (!firedA) {
                    firedA = true;
                    s["companionFreeRoam"] = false;
                    motion.cat2BannerAt = nextT;
                    motion.cat2BannerFree = false;
                    stats.compFollowSwitch++;
                    addRipple(motion.cat2Pos + QPointF(0, -30), QColor("#38BDF8"),
                              QStringLiteral("Right-Click"));
                }
                double u = smooth01((nextT - 0.75) / 1.55);
                wantPos = QPointF(lerp(1080, 740, u), 590.0 - std::sin(u * kPi) * 85.0);
                cam.setTarget({lerp(940, 880, u), 545}, 1.38);
                phaseText = QStringLiteral("Right-Click Any Cat → Switch to Follow Mouse");
                phaseAccent = QColor("#38BDF8");
            } else if (nextT < 4.20) {
                if (!firedB) {
                    firedB = true;
                    s["yarn"] = false;
                }
                QPointF pillPt = selectorPillCenter(1); // Marmalade
                if (nextT < 2.72) {
                    wantPos = lerpPt(lastCursor, pillPt, smooth01((nextT - 2.35) / 0.37));
                } else {
                    if (!firedC) {
                        firedC = true;
                        applyPresetCoat(1);
                        addRipple(pillPt, QColor("#F5B856"), QStringLiteral("Marmalade"));
                    }
                    double u = smooth01((nextT - 2.72) / 1.48);
                    wantPos = QPointF(lerp(pillPt.x(), 1260, u), lerp(pillPt.y(), 640, u));
                    if (nextT >= 3.55 && !firedE) {
                        firedE = true;
                        motion.roll = nextT;
                        addRipple(wantPos, QColor("#F5B856"), QStringLiteral("Scroll flip"));
                    }
                }
                cam.setTarget({960, 520}, 1.44);
                phaseText = QStringLiteral("Select Preset: Marmalade  •  Scroll to Flip");
                phaseAccent = QColor("#F5B856");
            } else if (nextT < 5.90) {
                QPointF pillPt = selectorPillCenter(3); // Fox
                if (nextT < 4.58) {
                    wantPos = lerpPt(lastCursor, pillPt, smooth01((nextT - 4.20) / 0.38));
                } else {
                    if (activePresetIdx != 6) {
                        applyPresetCoat(6);
                        addRipple(pillPt, QColor("#F472B6"), QStringLiteral("Fox"));
                    }
                    double u = smooth01((nextT - 4.58) / 1.32);
                    wantPos = QPointF(lerp(pillPt.x(), 660, u), lerp(pillPt.y(), 635, u));
                }
                cam.setTarget({950, 520}, 1.46);
                phaseText = QStringLiteral("Select Preset: Fox  •  Natural Follow");
                phaseAccent = QColor("#F472B6");
            } else {
                QPointF pillPt = selectorPillCenter(4); // Siamese
                if (nextT < 6.26) {
                    wantPos = lerpPt(lastCursor, pillPt, smooth01((nextT - 5.90) / 0.36));
                } else {
                    if (activePresetIdx != 4) {
                        applyPresetCoat(4);
                        addRipple(pillPt, QColor("#38BDF8"), QStringLiteral("Siamese"));
                    }
                    double u = smooth01((nextT - 6.26) / 1.70);
                    wantPos = QPointF(lerp(pillPt.x(), 1180, u) + std::sin(u * kPi * 5.0) * 18.0,
                                      lerp(pillPt.y(), 640, u));
                    if (nextT >= 7.25 && !firedD) {
                        firedD = true;
                        motion.happy = nextT;
                        addRipple(wantPos, QColor("#F472B6"), QStringLiteral("Gentle shake ♥"));
                    }
                }
                cam.setTarget({960, 525}, 1.46);
                phaseText = QStringLiteral("Select Preset: Siamese  •  Shake for Hearts ♥");
                phaseAccent = QColor("#38BDF8");
            }
            break;
        }
        case 1: { // Detailed Tiger Stalking: Act 1 Cardboard Box -> Act 2 Laser Lock
            if (nextT < 6.22) {
                fadeOverlay = nextT > 5.92 ? smooth01((nextT - 5.92) / 0.30) : 0.0;
                if (nextT < 0.45) {
                    double u = smooth01(nextT / 0.45);
                    wantPos = QPointF(lerp(520, 625, u), lerp(565, 550, u));
                    motion.ball = wantPos + QPointF(0, 12);
                    motion.ballZ = 18.0;
                    motion.ballGrabbedRef(0) = true;
                    phaseText = QStringLiteral("Act 1 • Throwing Yarn Ball Far Away...");
                    phaseAccent = QColor("#F472B6");
                } else if (!ballThrew) {
                    ballThrew = true;
                    motion.ballGrabbedRef(0) = false;
                    motion.speed = {520.0, 14.0};
                    motion.ballVz = 285.0;
                    motion.ballThrownAt = nextT;
                    addRipple(wantPos, QColor("#F472B6"), QStringLiteral("Throw!"));
                } else {
                    wantPos = lerpPt({625, 550}, {1620, 310}, smooth01((nextT - 0.45) / 1.1));
                    bool inBox = motion.stalkProp[0].active && motion.stalkProp[0].kind == 4;
                    if (inBox) {
                        double midX = lerp(motion.catPos.x(), motion.ball.x(), 0.38);
                        cam.setTarget({midX, 585}, 1.54);
                        double age = nextT - motion.stalkProp[0].bornAt;
                        phaseText = age > 1.75
                                        ? QStringLiteral("Act 1 • Butt-Wiggle... Ready to Strike!")
                                        : QStringLiteral("Act 1 • Cardboard Box Stealth & Tiptoe");
                        phaseAccent = QColor("#F5B856");
                    } else if (lastCatStep.bounding || lastCatStep.pouncing) {
                        double midX = lerp(motion.catPos.x(), motion.ball.x(), 0.50);
                        cam.setTarget({midX, 595}, 1.34);
                        phaseText = QStringLiteral("Act 1 • Box Pop! Leap-by-Leap Tiger Bounds");
                        phaseAccent = QColor("#F472B6");
                    } else {
                        double midX = lerp(motion.catPos.x(), motion.ball.x(), 0.50);
                        cam.setTarget({midX, 595}, 1.36);
                        phaseText = QStringLiteral("Act 1 • Pounce & Bat!");
                        phaseAccent = QColor("#34D399");
                    }
                }
            } else {
                if (!act2Started)
                    initStalkAct2(nextT);
                fadeOverlay = nextT < 6.52 ? (1.0 - smooth01((nextT - 6.22) / 0.30)) : 0.0;
                double at = nextT - 6.22;
                if (at < 0.36) {
                    if (!ballThrew) {
                        ballThrew = true;
                        motion.ball2.speed = {-460.0, 10.0};
                        motion.ball2.vz = 260.0;
                        motion.ball2.thrownAt = nextT;
                        addRipple({1240, 575}, QColor("#34D399"), QStringLiteral("Throw!"));
                    }
                    wantPos = lerpPt({1225, 575}, {360, 320}, smooth01(at / 0.36));
                    phaseText = QStringLiteral("Act 2 • Tactical Laser Reticle Lock-On");
                    phaseAccent = QColor("#EF4444");
                } else {
                    wantPos = {360, 320};
                    bool laserOn = motion.stalkProp[2].active && motion.stalkProp[2].kind == 5;
                    if (laserOn) {
                        double midX = lerp(motion.cat2Pos.x(), motion.ball2.pos.x(), 0.48);
                        cam.setTarget({midX, 595}, 1.44);
                        phaseText = QStringLiteral("Act 2 • Laser Stalk • Creep & Butt-Wiggle");
                        phaseAccent = QColor("#EF4444");
                    } else if (lastCompStep.bounding || lastCompStep.pouncing) {
                        double midX = lerp(motion.cat2Pos.x(), motion.ball2.pos.x(), 0.50);
                        cam.setTarget({midX, 600}, 1.38);
                        phaseText = QStringLiteral("Act 2 • Bounds & Pounce on Tennis Ball!");
                        phaseAccent = QColor("#34D399");
                    } else {
                        double midX = lerp(motion.cat2Pos.x(), motion.ball2.pos.x(), 0.50);
                        cam.setTarget({midX, 600}, 1.40);
                        phaseText = QStringLiteral("Act 2 • Pounce & Play!");
                        phaseAccent = QColor("#34D399");
                    }
                }
            }
            break;
        }
        case 2: { // Free Roam -> Transition to Koi Pond
            if (nextT < 3.50) {
                wantPos = {560 + std::sin(nextT * 1.1) * 90.0, 500};
                cam.setTarget({860, 635}, 1.24);
                phaseText = QStringLiteral("Free Roam • Chasing & Batting Yarn Ball");
                phaseAccent = QColor("#F472B6");
            } else {
                if (!firedA) {
                    firedA = true;
                    motion.demoForcePond[0] = true;
                    addRipple(motion.pond.pos + QPointF(-95, 0), QColor("#38BDF8"),
                              QStringLiteral("Head to pond"));
                }
                if (nextT >= 3.90 && !firedB) {
                    firedB = true;
                    motion.demoForcePond[2] = true;
                }
                double ph = std::max(0.0, nextT - 5.2) * 1.05;
                wantPos = (nextT < 5.9)
                              ? lerpPt(lastCursor, motion.pond.pos + QPointF(-40, 20), smooth01((nextT - 3.5) / 2.4))
                              : QPointF(motion.pond.pos.x() + std::sin(ph) * 95.0,
                                        motion.pond.pos.y() + std::cos(ph * 1.35) * 44.0);
                overrideHandSpd = (nextT >= 6.0) ? 125.0 : -1.0;

                if (lastCatStep.pondPerched || lastCompStep.pondPerched) {
                    cam.setTarget({motion.pond.pos.x(), motion.pond.pos.y() - 18.0}, 1.72);
                    phaseText = QStringLiteral("Multi-Cat Pond Play • Dipping Paws & Splashing Koi");
                    phaseAccent = QColor("#38BDF8");
                } else if (lastCatStep.pondClimbing || lastCompStep.pondClimbing) {
                    cam.setTarget({motion.pond.pos.x(), motion.pond.pos.y() - 14.0}, 1.56);
                    phaseText = QStringLiteral("Climbing Onto Stone Rim Together");
                    phaseAccent = QColor("#34D399");
                } else {
                    double midX = lerp(motion.catPos.x(), motion.pond.pos.x(), 0.60);
                    cam.setTarget({midX, 625}, 1.34);
                    phaseText = QStringLiteral("Activity Switch • Leaving Ball for Koi Pond");
                    phaseAccent = QColor("#F5B856");
                }
            }
            break;
        }
        case 3: { // 2.05x Macro Close-Up: Pet Head Left/Right, Belly Rub, Locked Hug, Escape
            double k = s.value("size").toDouble() / 64.0;
            double headX = motion.catPos.x() + std::cos(motion.catHeading) * 9.0 * k;
            double headY = motion.catPos.y() - 32.0 * k;
            double torsoX = motion.catPos.x();
            double torsoY = motion.catPos.y() - 13.0 * k;

            if (nextT < 1.15) {
                wantPos = lerpPt({960, 620}, {1015, 620}, smooth01(nextT / 1.15));
                phaseText = QStringLiteral("Following Cursor Up Close...");
                phaseAccent = QColor("#F5B856");
            } else if (nextT < 2.45) {
                if (nextT < 1.40) {
                    wantPos = lerpPt(lastCursor, {headX - 18.0 * k, headY}, smooth01((nextT - 1.15) / 0.25));
                } else {
                    double osc = std::sin((nextT - 1.40) * 10.0) * 10.0;
                    wantPos = {headX - 18.0 * k + osc, headY};
                    overrideHandSpd = 155.0;
                    if (!firedA) {
                        firedA = true;
                        addRipple(wantPos, QColor("#F472B6"), QStringLiteral("Pet left"));
                    }
                }
                phaseText = QStringLiteral("Pet Head Left → Blissful Lean & Purr ♥");
                phaseAccent = QColor("#F472B6");
            } else if (nextT < 3.80) {
                if (nextT < 2.75) {
                    wantPos = lerpPt(lastCursor, {headX + 18.0 * k, headY}, smooth01((nextT - 2.45) / 0.30));
                } else {
                    double osc = std::sin((nextT - 2.75) * 10.0) * 10.0;
                    wantPos = {headX + 18.0 * k + osc, headY};
                    overrideHandSpd = 155.0;
                    if (!firedB) {
                        firedB = true;
                        addRipple(wantPos, QColor("#F472B6"), QStringLiteral("Pet right"));
                    }
                }
                phaseText = QStringLiteral("Pet Head Right → Follows Your Hand");
                phaseAccent = QColor("#F472B6");
            } else if (nextT < 8.75) {
                if (nextT < 4.15) {
                    wantPos = lerpPt(lastCursor, {torsoX, torsoY}, smooth01((nextT - 3.80) / 0.35));
                    phaseText = QStringLiteral("Rub Belly Gently...");
                    phaseAccent = QColor("#F5B856");
                } else if (!motion.bellyPlaying) {
                    double osc = std::sin((nextT - 4.15) * 11.5) * 11.0;
                    wantPos = {torsoX + osc, torsoY};
                    overrideHandSpd = 125.0;
                    phaseText = QStringLiteral("Rub Belly Gently...");
                    phaseAccent = QColor("#F5B856");
                } else {
                    wantPos = motion.pos;
                    overrideHandSpd = 45.0;
                    if (!firedC) {
                        firedC = true;
                        addRipple(motion.pos, QColor("#F472B6"), QStringLiteral("Locked in hug!"));
                    }
                    if (nextT >= 6.75 && nextT < 7.15 && !firedD) {
                        firedD = true;
                        addRipple(motion.pos, QColor("#F5B856"), QStringLiteral("Gentle pull — still held!"));
                    }
                    phaseText = QStringLiteral("Belly-Play Hug • Cursor Locked in Paws! (Kicks & Nibbles)");
                    phaseAccent = QColor("#F472B6");
                }
            } else {
                allowTug = false;
                double u = smooth01((nextT - 8.75) / 0.45);
                wantPos = lerpPt(motion.pos, {motion.catPos.x() + 250.0, motion.catPos.y() - 35.0},
                                 std::min(1.0, u * 1.4));
                overrideHandSpd = (nextT < 9.05) ? 1750.0 : 110.0;
                if (!firedE) {
                    firedE = true;
                    addRipple(motion.pos, QColor("#38BDF8"), QStringLiteral("Yank to escape!"));
                }
                phaseText = QStringLiteral("Pull Fast to Escape Hug!");
                phaseAccent = QColor("#38BDF8");
            }
            cam.setTarget({motion.catPos.x() + 25.0, motion.catPos.y() - 30.0}, 2.05);
            break;
        }
        case 4: { // 2.0x Dynamic Tracking Camera: Top Window Cat Kicking Prop Down
            wantPos = {940, 740};
            const ShelfProp &mug = motion.shelfProps[0];
            bool mugDynamic = mug.active && (mug.state == ShelfProp::State::falling ||
                                             mug.state == ShelfProp::State::landed ||
                                             mug.state == ShelfProp::State::poofing);
            if (mug.active && mug.state == ShelfProp::State::poofing && mugPoofedAt < 0.0)
                mugPoofedAt = nextT;

            if (mugDynamic || (mugPoofedAt >= 0.0 && nextT - mugPoofedAt < 1.35)) {
                double ty = mug.active ? std::clamp(mug.pos.y(), 360.0, 815.0) : 815.0;
                double tx = mug.active ? lerp(mug.pos.x(), motion.catPos.x(), 0.35) : motion.catPos.x();
                cam.setTarget({tx, ty}, 1.44);
                if (mug.active && mug.state == ShelfProp::State::falling) {
                    phaseText = QStringLiteral("DELIBERATE KICK! Gravity Tumble Down...");
                    phaseAccent = QColor("#F472B6");
                } else {
                    phaseText = QStringLiteral("2 Bounces + Poof • Floor Cat Startles!");
                    phaseAccent = QColor("#34D399");
                }
            } else if (mugPoofedAt >= 0.0) {
                cam.setTarget({1240, 305}, 1.72);
                phaseText = QStringLiteral("Right Wing • Tabby & Cream Patrol the Rail");
                phaseAccent = QColor("#F5B856");
            } else if (motion.shelfCats[0].active) {
                double tx = mug.active ? lerp(motion.shelfCats[0].pos.x(), mug.pos.x(), 0.45)
                                       : motion.shelfCats[0].pos.x();
                cam.setTarget({tx, 305}, 1.94);
                int st = motion.shelfCats[0].state;
                if (st == 3)
                    phaseText = QStringLiteral("Deadpan Stare at Coffee Mug...");
                else if (st == 4)
                    phaseText = QStringLiteral("Paw Nudge • Testing the Edge!");
                else if (st == 5)
                    phaseText = QStringLiteral("DELIBERATE KICK! Shoving It Off!");
                else
                    phaseText = QStringLiteral("4-Beat Zero-Slip Catwalk on Window Edge");
                phaseAccent = (st >= 4) ? QColor("#F472B6") : QColor("#F5B856");
            }
            break;
        }
        case 5: { // 1.72x Macro Close-Up: Desk Cat Typing, ? / ! & Live Gaze Tracking
            if (nextT < 3.15) {
                if (nextT >= 0.14 && nextT - lastTypeAt >= 0.088 && typedChars < kTypingCmdLen) {
                    lastTypeAt = nextT;
                    motion.typedAt = nextT;
                    motion.typeKey++;
                    motion.typeBeat = !motion.typeBeat;
                    activeKey = QString(kTypingCmd[typedChars]);
                    typedChars++;
                    stats.typedKeyCount++;
                }
                wantPos = {860, 610};
                cam.setTarget({1050, 580}, 1.72);
                phaseText = QStringLiteral("Live Typing • Desk Cat Imitates Every Keystroke");
                phaseAccent = QColor("#38BDF8");
            } else if (nextT < 4.05) {
                if (!firedA && nextT >= 3.25) {
                    firedA = true;
                    typedQ = true;
                    activeKey = QStringLiteral("?");
                    motion.typedAt = nextT;
                    motion.typeKey++;
                    motion.typeBeat = !motion.typeBeat;
                    motion.questionAt = nextT;
                    motion.questionSide = false;
                    addRipple({motion.buddyDesk.x() - 28, motion.buddyDesk.y() - 95}, QColor("#38BDF8"),
                              QStringLiteral("Typed '?'"));
                }
                wantPos = {860, 610};
                cam.setTarget({1050, 580}, 1.72);
                phaseText = QStringLiteral("Typed '?' → Curious Head Tilt Reaction");
                phaseAccent = QColor("#38BDF8");
            } else if (nextT < 5.45) {
                if (!firedB && nextT >= 4.10) {
                    firedB = true;
                    typedBang = true;
                    activeKey = QStringLiteral("!");
                    motion.typedAt = nextT;
                    motion.typeKey++;
                    motion.typeBeat = !motion.typeBeat;
                    motion.exclaimAt = nextT;
                    addRipple({motion.buddyDesk.x() + 18, motion.buddyDesk.y() - 95}, QColor("#F472B6"),
                              QStringLiteral("Typed '!'"));
                }
                wantPos = {860, 610};
                cam.setTarget({1050, 580}, 1.72);
                phaseText = QStringLiteral("Typed '!' → Surprised Alert Hop");
                phaseAccent = QColor("#F472B6");
            } else {
                double ph = nextT - 5.45;
                wantPos = QPointF(1030.0 + std::sin(ph * 1.95 - 1.1) * 470.0,
                                  430.0 + std::sin(ph * 3.1) * 120.0);
                cam.setTarget({1050, 600}, 1.44);
                if (!firedC && nextT >= 6.45) {
                    firedC = true;
                    addRipple(wantPos, QColor("#34D399"), QStringLiteral("Glasses track cursor"));
                }
                phaseText = QStringLiteral("Typing Paused • Round Glasses Track Cursor Live");
                phaseAccent = QColor("#34D399");
            }
            break;
        }
        case 6: { // Alt+Scroll Resize & Cozy Movie Mode
            if (nextT < 1.65) {
                double u = smooth01(nextT / 1.45);
                int sz = int(std::lround(lerp(68, 126, u)));
                s["size"] = double(sz);
                motion.catResizePx = sz;
                motion.catResizeAt = nextT;
                wantPos = motion.catPos + QPointF(0, -28.0 * (sz / 64.0));
                cam.setTarget({motion.catPos.x(), 590}, 1.32);
                if (!firedA) {
                    firedA = true;
                    addRipple(wantPos, QColor("#F5B856"), QStringLiteral("Alt + Scroll"));
                }
                phaseText = QStringLiteral("Alt + Scroll • Resize Any Cat Live");
                phaseAccent = QColor("#F5B856");
            } else if (nextT < 3.15) {
                QPointF mugPos = motion.shelfProps[0].active ? motion.shelfProps[0].pos : QPointF(960, 170);
                if (nextT < 2.00) {
                    wantPos = lerpPt(lastCursor, mugPos + QPointF(0, -18), smooth01((nextT - 1.65) / 0.35));
                } else {
                    double ru = smooth01((nextT - 2.00) / 0.95);
                    int pct = int(std::lround(lerp(100, 175, ru)));
                    s["shelfPropSize"] = double(pct);
                    motion.shelfPropResizePct = pct;
                    motion.shelfPropResizePos = mugPos;
                    motion.shelfPropResizeAt = nextT;
                    wantPos = mugPos + QPointF(0, -18);
                    if (!firedB) {
                        firedB = true;
                        addRipple(wantPos, QColor("#F5B856"), QStringLiteral("Alt + Scroll"));
                    }
                }
                cam.setTarget({960, 390}, 1.24);
                phaseText = QStringLiteral("Alt + Scroll • Resize Window Props Live");
                phaseAccent = QColor("#F5B856");
            } else if (nextT < 4.70) {
                QPointF pPos = motion.pond.pos;
                if (nextT < 3.55) {
                    wantPos = lerpPt(lastCursor, pPos, smooth01((nextT - 3.15) / 0.40));
                } else {
                    double ru = smooth01((nextT - 3.55) / 0.95);
                    int pct = int(std::lround(lerp(95, 148, ru)));
                    s["pondSize"] = double(pct);
                    motion.pond.scale = pct * 0.01;
                    motion.pondResizePct = pct;
                    motion.pondResizeIdx = 0;
                    motion.pondResizeAt = nextT;
                    wantPos = pPos;
                    if (!firedC) {
                        firedC = true;
                        addRipple(wantPos, QColor("#F5B856"), QStringLiteral("Alt + Scroll"));
                    }
                }
                cam.setTarget({pPos.x() + 180, 620}, 1.24);
                phaseText = QStringLiteral("Alt + Scroll • Resize Koi Pond Live");
                phaseAccent = QColor("#F5B856");
            } else {
                if (!movieTriggered) {
                    movieTriggered = true;
                    s["movieMode"] = true;
                    showCursor = false;
                    addRipple({960, 540}, QColor("#34D399"), QStringLiteral("Movie mode"));
                }
                cam.setTarget({960, 540}, 1.0);
                phaseText = QStringLiteral("Movie / Fullscreen Mode • Whole Pack Gathers With Popcorn");
                phaseAccent = QColor("#34D399");
            }
            double targetMix = movieTriggered ? 1.0 : 0.0;
            movieMix += (targetMix - movieMix) * (1.0 - std::exp(-3.4 * dt));
            break;
        }
        }

        if (hasLastCursor) {
            QPointF d = wantPos - lastCursor;
            motion.handDelta = d;
            motion.handSpeed = (overrideHandSpd >= 0.0) ? overrideHandSpd : (std::hypot(d.x(), d.y()) / dt);
        } else {
            motion.handDelta = {};
            motion.handSpeed = 0.0;
        }
        motion.hasHandSpeed = true;
        motion.move(wantPos, nextT);
        lastCursor = wantPos;
        hasLastCursor = true;
    }

    void stepFrame() {
        double nextT = t + kDt;
        bool allowTug = true;
        applySceneChoreography(nextT, kDt, allowTug);
        cam.update(kDt, currentIdx == 4 ? 4.8 : 5.4);

        bool inMovie = s.value("movieMode").toBool();
        motion.movieActive = inMovie;
        bool yarn = s.value("yarn").toBool();
        if (!inMovie && yarn)
            motion.bounceBalls({double(kStageW), double(kStageH)}, kDt);

        if (!inMovie && s.value("pondEnabled", true).toBool() && motion.pond.active)
            motion.pond.scale = s.value("pondSize", 100.0).toDouble() * 0.01;
        else if (inMovie)
            motion.pond.active = false;

        ShelfStep sStep = stepShelf(motion, s, nextT, {kStageW, kStageH});

        if (!shelfPropsPlaced && (currentIdx == 4 || currentIdx == 6)) {
            shelfPropsPlaced = true;
            double sy = s.value("shelfY").toDouble();
            double ps = s.value("shelfPropSize", 100.0).toDouble() * 0.01;
            for (auto &sp : motion.shelfProps)
                sp.active = false;
            if (currentIdx == 4) {
                auto putProp = [&](int slot, int kind, double x) {
                    ShelfProp &sp = motion.shelfProps[slot];
                    sp = ShelfProp{};
                    sp.active = true;
                    sp.kind = kind;
                    sp.state = ShelfProp::State::resting;
                    sp.pos = {x, sy};
                    sp.bornAt = nextT;
                    sp.stateAt = nextT;
                    sp.scale = ps;
                };
                putProp(0, 0, 700.0);  // Hero Coffee Mug!
                putProp(1, 2, 1320.0); // Cactus Pot
                putProp(2, 1, 210.0);  // Mini Succulent
                if (motion.shelfCats[0].active) {
                    motion.shelfCats[0].pos = {530.0, sy};
                    motion.shelfCats[0].heading = 0.0;
                }
                if (motion.shelfCats[1].active) {
                    motion.shelfCats[1].pos = {1490.0, sy};
                    motion.shelfCats[1].heading = kPi;
                }
                if (motion.shelfCats[2].active) {
                    motion.shelfCats[2].pos = {1020.0, sy};
                    motion.shelfCats[2].heading = 0.0;
                }
            } else {
                ShelfProp &sp = motion.shelfProps[0];
                sp = ShelfProp{};
                sp.active = true;
                sp.kind = 0;
                sp.state = ShelfProp::State::resting;
                sp.pos = {960.0, sy};
                sp.bornAt = nextT;
                sp.stateAt = nextT;
                sp.scale = ps;
                if (motion.shelfCats[0].active) {
                    motion.shelfCats[0].pos = {290.0, sy};
                    motion.shelfCats[0].heading = 0.0;
                }
            }
        }

        CatStep step = stepCat(motion, s, nextT, {kStageW, kStageH});
        ExtraFloorStep efStep = stepExtraFloorCats(motion, s, nextT, {kStageW, kStageH});
        int mainWrestle = step.ballWrestling ? step.holdBallIdx : -1;
        BuddyStep c2Step{};
        if (s.value("companion", true).toBool())
            c2Step = stepCompanion(motion, s, nextT, {kStageW, kStageH}, mainWrestle, -1);
        int compWrestle = c2Step.ballWrestling ? c2Step.holdBallIdx : -1;
        BuddyStep bStep{};
        if (s.value("buddy", true).toBool())
            bStep = stepBuddy(motion, s, nextT, {kStageW, kStageH}, mainWrestle, compWrestle);

        lastCatStep = step;
        lastCompStep = c2Step;

        auto holdBallAt = [&](int idx, QPointF hp) {
            if (idx < 0 || idx >= motion.activeBalls() || motion.ballGrabbed(idx))
                return;
            QPointF &bp = motion.ballPosRef(idx);
            double &bz = motion.ballHeightRef(idx);
            bp += (hp - bp) * (1.0 - std::exp(-16.0 * kDt));
            motion.ballVelRef(idx) = {};
            bz += (4.0 - bz) * (1.0 - std::exp(-14.0 * kDt));
            motion.ballVertVelRef(idx) = 0;
        };
        int heldByCat = (step.holdBall && step.holdBallIdx >= 0) ? step.holdBallIdx : -1;
        int heldByComp = (c2Step.holdBall && c2Step.holdBallIdx >= 0) ? c2Step.holdBallIdx : -1;
        int heldByBuddy = (bStep.holdBall && bStep.holdBallIdx >= 0) ? bStep.holdBallIdx : -1;
        if (!inMovie && yarn && heldByCat >= 0)
            holdBallAt(heldByCat, step.holdBallPos);
        if (!inMovie && yarn && heldByComp >= 0 && heldByComp != heldByCat)
            holdBallAt(heldByComp, c2Step.holdBallPos);
        if (!inMovie && yarn && heldByBuddy >= 0 && heldByBuddy != heldByCat && heldByBuddy != heldByComp)
            holdBallAt(heldByBuddy, bStep.holdBallPos);

        auto rand01 = [&]() { return std::generate_canonical<double, 24>(rng); };
        auto applyBat = [&](int ballIdx, int style, QPointF dir) {
            if (ballIdx < 0 || ballIdx >= motion.activeBalls() || motion.ballGrabbed(ballIdx))
                return;
            QPointF &bvel = motion.ballVelRef(ballIdx);
            double &bvz = motion.ballVertVelRef(ballIdx);
            if (style == 1) {
                double kick = 170.0 + rand01() * 120.0;
                bvel = QPointF(dir.x() * kick + (rand01() - .5) * 90.0,
                               dir.y() * kick + (rand01() - .5) * 90.0);
                bvz = 35.0 + rand01() * 50.0;
            } else if (style == 3) {
                double kick = 460.0 + rand01() * 220.0;
                bvel = dir * kick;
                bvz = 200.0 + rand01() * 140.0;
            } else {
                double kick = 440.0 + rand01() * 220.0;
                bvel = QPointF(dir.x() * kick + (rand01() - .5) * 160.0,
                               dir.y() * kick + (rand01() - .5) * 160.0);
                bvz = 220.0 + rand01() * 140.0;
            }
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

        if (allowTug && step.tugCursor) {
            motion.pos = step.tugTarget;
            lastCursor = step.tugTarget;
        }

        // Telemetry checks.
        if (currentIdx == 1 && !act2Started) {
            if (motion.stalkProp[0].active && motion.stalkProp[0].kind == 4)
                stats.boxFrames++;
            if (step.bounding || step.pouncing)
                stats.act1BoundFrames++;
        } else if (currentIdx == 1 && act2Started) {
            if (motion.stalkProp[2].active && motion.stalkProp[2].kind == 5)
                stats.laserFrames++;
            if (c2Step.bounding || c2Step.pouncing)
                stats.act2BoundFrames++;
        }
        if (currentIdx == 2 && nextT < 3.5 && (step.roaming || step.active))
            stats.roamFrames++;
        if (step.pondPerched)
            stats.pondFramesMain++;
        if (c2Step.pondPerched)
            stats.pondFramesComp++;
        if (step.pettingHead)
            stats.headPetFrames++;
        if (step.bellyPlaying)
            stats.bellyFrames++;
        if (sStep.propNudged)
            stats.shelfNudges++;
        if (sStep.propShoved)
            stats.shelfShoves++;
        if (sStep.propBounced)
            stats.shelfBounces++;
        if (inMovie)
            stats.movieFrames++;

        t = nextT;
    }

    void renderStage(QPainter &p, bool showHud) const {
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);

        // 1) World-space GPU-resolution studio camera pass.
        p.save();
        p.translate(double(kStageW) * 0.5, double(kStageH) * 0.5);
        p.scale(cam.zoom, cam.zoom);
        p.translate(-cam.focus.x(), -cam.focus.y());

        drawStageBackdrop(p, meta().stage, t, movieMix);
        if (currentIdx == 0) {
            double pulse = presetPulseAt >= 0.0 ? std::exp(-std::max(0.0, t - presetPulseAt) * 5.0) : 0.0;
            drawSelectorBar(p, activePresetIdx, pulse);
        }
        if (currentIdx == 5 && t < 5.6) {
            double kp = motion.typedAt >= 0.0 ? std::exp(-std::max(0.0, t - motion.typedAt) * 10.0) : 0.0;
            double fade = t > 5.0 ? (1.0 - smooth01((t - 5.0) / 0.6)) : 1.0;
            p.save();
            p.setOpacity(fade);
            drawTypingTerminal(p, typedChars, typedQ, typedBang, kp, activeKey, t);
            p.restore();
        }
        drawWorld(p, motion, s, backend, t);
        double invCursorScale = 1.0 / std::sqrt(std::max(1.0, cam.zoom));
        drawDemoCursor(p, motion.pos, ripples, t, showCursor && !s.value("movieMode").toBool(),
                       invCursorScale);
        p.restore();

        // 2) Crisp fixed screen-space overlays (unclipped top bar + cross-dissolve + phase pill).
        drawTopBar(p, meta().stage, movieMix);
        if (fadeOverlay > 0.005)
            p.fillRect(0, 0, kStageW, kStageH, QColor(30, 24, 44, int(255 * std::clamp(fadeOverlay, 0.0, 1.0))));

        drawPhasePill(p, phaseText, phaseAccent, currentIdx == 4);

        if (showHud) {
            QColor accent(meta().accentHex);
            QRectF card(28, 60, 520, 92);
            p.setPen(QPen(accent, 1.5));
            p.setBrush(QColor(18, 14, 28, 224));
            p.drawRoundedRect(card, 16, 16);

            p.setPen(accent);
            p.setFont(uiFont(12, QFont::Bold));
            p.drawText(QRectF(card.left() + 20, card.top() + 14, card.width() - 40, 20),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       QString("DEMO %1 / %2  •  CAT CURSOR HD").arg(meta().number).arg(kSceneCount));

            p.setPen(QColor("#FFF8EE"));
            p.setFont(uiFont(22, QFont::Bold));
            p.drawText(QRectF(card.left() + 20, card.top() + 34, card.width() - 40, 28),
                       Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(meta().title));

            p.setPen(QColor(255, 248, 238, 185));
            p.setFont(uiFont(13, QFont::Medium));
            p.drawText(QRectF(card.left() + 20, card.top() + 63, card.width() - 40, 20),
                       Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(meta().subtitle));

            double prog = std::clamp(t / meta().durationSec, 0.0, 1.0);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 248, 238, 28));
            p.drawRect(0, kStageH - 6, kStageW, 6);
            p.setBrush(accent);
            p.drawRect(QRectF(0, kStageH - 6, kStageW * prog, 6));
        }
    }

  private:
    Backend backend{false};
    QVariantMap s;
    Motion motion;
    StudioCamera cam;
    std::vector<CursorRipple> ripples;
    std::mt19937 rng{20261229u};
    Telemetry stats;
    CatStep lastCatStep{};
    BuddyStep lastCompStep{};
    int currentIdx = 0;
    double t = 0.0;
    QPointF lastCursor{};
    bool hasLastCursor = false;
    double movieMix = 0.0;
    double fadeOverlay = 0.0;
    bool showCursor = true;
    bool ballThrew = false;
    bool act2Started = false;
    bool firedA = false, firedB = false, firedC = false, firedD = false, firedE = false;
    double lastTypeAt = -10.0;
    bool shelfPropsPlaced = false;
    double mugPoofedAt = -10.0;
    bool movieTriggered = false;
    int activePresetIdx = 0;
    double presetPulseAt = -10.0;
    int typedChars = 0;
    bool typedQ = false;
    bool typedBang = false;
    QString activeKey;
    QString phaseText;
    QColor phaseAccent{"#F5B856"};
};

int exportScenes(const QString &exportDir, int onlyScene) {
    QDir dir(exportDir);
    if (!dir.mkpath(QStringLiteral("."))) {
        qCritical("Failed to create export dir: %s", qPrintable(exportDir));
        return 1;
    }
    DemoPlayer player;
    QImage canvas(kStageW, kStageH, QImage::Format_ARGB32_Premultiplied);
    if (canvas.bytesPerLine() != kStageW * 4) {
        qCritical("Unexpected canvas stride: %d", int(canvas.bytesPerLine()));
        return 1;
    }

    int startIdx = (onlyScene >= 1 && onlyScene <= kSceneCount) ? (onlyScene - 1) : 0;
    int endIdx = (onlyScene >= 1 && onlyScene <= kSceneCount) ? onlyScene : kSceneCount;
    for (int idx = startIdx; idx < endIdx; ++idx) {
        player.loadScene(idx);
        const SceneMeta &m = player.meta();
        const int totalFrames = int(std::lround(m.durationSec * kFps));
        const QString outPath = dir.filePath(QString::fromUtf8(m.fileName));
        const QString cmd = QStringLiteral(
                                "ffmpeg -y -loglevel error -f rawvideo -pix_fmt bgra -s %1x%2 -r 60 -i - "
                                "-c:v libx264 -crf 14 -preset medium -pix_fmt yuv420p -movflags +faststart \"%3\"")
                                .arg(kStageW)
                                .arg(kStageH)
                                .arg(outPath);
        FILE *pipe = ::popen(cmd.toLocal8Bit().constData(), "w");
        if (!pipe) {
            qCritical("Failed to launch ffmpeg for %s", qPrintable(outPath));
            return 1;
        }
        const size_t frameBytes = size_t(kStageW) * size_t(kStageH) * 4;
        for (int f = 0; f < totalFrames; ++f) {
            player.stepFrame();
            QPainter p(&canvas);
            player.renderStage(p, false);
            p.end();
            if (std::fwrite(canvas.constBits(), 1, frameBytes, pipe) != frameBytes) {
                qCritical("Short write to ffmpeg on scene %d frame %d", m.number, f);
                ::pclose(pipe);
                return 1;
            }
        }
        int rc = ::pclose(pipe);
        if (rc != 0) {
            qCritical("ffmpeg exited %d for %s", rc, qPrintable(outPath));
            return 1;
        }
        const Telemetry &st = player.telemetry();
        qInfo("exported %s (%df, presets=%d compFollow=%d box=%d act1B=%d laser=%d act2B=%d roam=%d pond=%d/%d pet=%d belly=%d shelf=n:%d/s:%d/b:%d keys=%d movie=%d)",
              m.fileName, totalFrames, st.presetSwitches, st.compFollowSwitch, st.boxFrames,
              st.act1BoundFrames, st.laserFrames, st.act2BoundFrames, st.roamFrames, st.pondFramesMain,
              st.pondFramesComp, st.headPetFrames, st.bellyFrames, st.shelfNudges, st.shelfShoves,
              st.shelfBounces, st.typedKeyCount, st.movieFrames);
    }
    return 0;
}

class DemoWindow : public QRasterWindow {
  public:
    explicit DemoWindow(int initialScene) {
        setTitle(QStringLiteral("Cat Cursor — HD Demo Visualizer"));
        resize(1280, 720);
        player.loadScene(initialScene);
        timer.setTimerType(Qt::PreciseTimer);
        connect(&timer, &QTimer::timeout, this, [this] {
            if (!paused) {
                player.stepFrame();
                if (player.sceneTime() >= player.meta().durationSec)
                    player.loadScene((player.sceneIndex() + 1) % kSceneCount);
            }
            update();
        });
        timer.start(16);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(0, 0, width(), height(), QColor("#241E33"));
        double sx = double(width()) / double(kStageW);
        double sy = double(height()) / double(kStageH);
        double sc = std::min(sx, sy);
        double ox = (double(width()) - double(kStageW) * sc) * 0.5;
        double oy = (double(height()) - double(kStageH) * sc) * 0.5;
        p.translate(ox, oy);
        p.scale(sc, sc);
        p.setClipRect(0, 0, kStageW, kStageH);
        player.renderStage(p, showHud);
    }

    void keyPressEvent(QKeyEvent *ev) override {
        if (ev->key() == Qt::Key_Q || ev->key() == Qt::Key_Escape) {
            close();
        } else if (ev->key() == Qt::Key_Space) {
            paused = !paused;
        } else if (ev->key() == Qt::Key_H) {
            showHud = !showHud;
        } else if (ev->key() == Qt::Key_F) {
            if (visibility() == QWindow::FullScreen)
                showNormal();
            else
                showFullScreen();
        } else if (ev->key() == Qt::Key_Right || ev->key() == Qt::Key_N) {
            player.loadScene((player.sceneIndex() + 1) % kSceneCount);
        } else if (ev->key() == Qt::Key_Left || ev->key() == Qt::Key_P) {
            player.loadScene((player.sceneIndex() + kSceneCount - 1) % kSceneCount);
        } else if (ev->key() >= Qt::Key_1 && ev->key() <= Qt::Key_7) {
            player.loadScene(ev->key() - Qt::Key_1);
        }
        update();
    }

  private:
    DemoPlayer player;
    QTimer timer;
    bool paused = false;
    bool showHud = true;
};

} // namespace

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("catcursor-demo"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Native 1080p 60fps Cat Cursor Macro Demo Visualizer"));
    parser.addHelpOption();
    QCommandLineOption exportOpt(QStringLiteral("export-dir"),
                                 QStringLiteral("Export all clips natively at 1920x1080 60fps to <dir>."),
                                 QStringLiteral("dir"));
    QCommandLineOption sceneOpt(QStringLiteral("scene"),
                                QStringLiteral("Start or export only scene number 1..7."),
                                QStringLiteral("number"));
    parser.addOption(exportOpt);
    parser.addOption(sceneOpt);
    parser.process(app);

    int onlyScene = 0;
    if (parser.isSet(sceneOpt))
        onlyScene = std::clamp(parser.value(sceneOpt).toInt(), 1, kSceneCount);

    if (parser.isSet(exportOpt))
        return exportScenes(parser.value(exportOpt), onlyScene);

    DemoWindow win(onlyScene >= 1 ? (onlyScene - 1) : 0);
    win.show();
    return app.exec();
}
