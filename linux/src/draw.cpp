#include "rig.h"
#include <QHash>
#include <QImage>
#include <QLinearGradient>
#include <QPainterPath>
#include <QPixmapCache>
#include <QRadialGradient>
#include <cmath>

/** @brief Load and cache a bundled premultiplied RGBA sprite from :/sprites/<name>.png. */
static const QImage &spriteImage(const QString &name) {
    static QHash<QString, QImage> cache;
    auto it = cache.find(name);
    if (it != cache.end())
        return *it;
    QImage img(":/sprites/" + name + ".png");
    if (!img.isNull())
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return *cache.insert(name, img);
}

static void drawSpriteCentered(QPainter &p, const QImage &img, QPointF center, double w, double h) {
    if (img.isNull() || w <= .1 || h <= .1)
        return;
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(center.x() - w * .5, center.y() - h * .5, w, h), img);
    p.restore();
}

static void drawSpriteFitCentered(QPainter &p, const QImage &img, QPointF center, double maxW, double maxH) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0)
        return;
    double s = std::min(maxW / img.width(), maxH / img.height());
    drawSpriteCentered(p, img, center, img.width() * s, img.height() * s);
}

static void drawSpriteBottomCentered(QPainter &p, const QImage &img, QPointF bottomCenter, double targetH) {
    if (img.isNull() || img.height() <= 0 || targetH <= .1)
        return;
    double w = targetH * double(img.width()) / double(img.height());
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(bottomCenter.x() - w * .5, bottomCenter.y() - targetH, w, targetH), img);
    p.restore();
}

/** @brief Keep the emoji and user image modes separate from the skeletal renderer. */
static void picture(QPainter &p, const QVariantMap &s, const Motion &m, double t) {
    p.save();
    if (m.ready) {
        double spd = std::hypot(m.catVel.x(), m.catVel.y());
        if (spd > 15) {
            double hop = std::abs(std::sin(t * 11)) * std::min(8.0, spd * .018);
            p.translate(0, -hop);
            p.rotate(std::clamp(m.catVel.x() * .025, -14.0, 14.0));
        }
    }
    if (t - m.roll < .36)
        p.rotate((t - m.roll) * 1000);
    if (m.held)
        p.scale(1, .85);
    auto file = s.value("image").toString();
    if (file.isEmpty()) {
        QFont font("Noto Color Emoji");
        font.setPixelSize(45);
        p.setFont(font);
        p.drawText(QRectF(-32, -32, 64, 64), Qt::AlignCenter, s.value("emoji").toString());
    } else {
        QPixmap image;
        if (!QPixmapCache::find(file, &image)) {
            image = QPixmap(file);
            if (!image.isNull())
                QPixmapCache::insert(file, image);
        }
        if (image.isNull())
            p.drawText(QPointF(), "?");
        else {
            auto size = image.size().scaled(56, 56, Qt::KeepAspectRatio);
            p.drawPixmap(QRect(-size.width() / 2, -size.height() / 2, size.width(), size.height()), image);
        }
    }
    p.restore();
}

/** @brief Draw a crisp white-outlined floating status/resize badge centered at a point. */
void drawFloatingBadge(QPainter &p, QPointF center, const QString &text, QColor color, int pixelSize) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QFont font("Sans Serif");
    font.setBold(true);
    font.setPixelSize(pixelSize);
    QPainterPath path;
    path.addText(0, 0, font, text);
    path.translate(center - path.boundingRect().center());
    p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(color);
    p.drawPath(path);
    p.fillPath(path, color);
    p.restore();
}

/** @brief Draw a tiny slanted keyboard in front of the paws that stays out across a typing burst. */
static void drawMiniKeyboard(QPainter &p, const Motion &m, double t) {
    constexpr double kHold = 2.5;
    constexpr double kFadeIn = .14;
    constexpr double kFadeOut = .40;
    double idle = t - m.typedAt;
    if (!m.ready || m.typedAt < 0 || idle > kHold)
        return;
    double spd = std::hypot(m.catVel.x(), m.catVel.y());
    if (spd > 65)
        return;
    double sessionAge = std::max(0.0, t - m.typeStartAt);
    double fadeIn = std::clamp(sessionAge / kFadeIn, 0.0, 1.0);
    double fadeOut = std::clamp((kHold - idle) / kFadeOut, 0.0, 1.0);
    double k = fadeIn * fadeOut;
    if (k <= .02)
        return;
    double dir = std::cos(m.catHeading) >= 0 ? 1.0 : -1.0;
    double cx = dir * 13.0;
    double cy = 28.0;
    double pulse = std::exp(-std::max(0.0, idle) * 14.0);
    p.save();
    p.translate(cx, cy + (1.0 - k) * 4.0);
    p.rotate(dir * 7.0);
    double bounce = 1.0 + .03 * pulse;
    p.scale(k * bounce, k * (.85 + .15 * k) * bounce);
    p.setOpacity(k);
    // Tight soft ground shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 70));
    p.drawRoundedRect(QRectF(-23.5, -5.0, 47.0, 15.0), 4.0, 4.0);
    drawSpriteFitCentered(p, spriteImage("mini_keyboard"), QPointF(0, 0), 54.0, 24.0);
    // Subtle warm active-key tap dot
    if (pulse > .18) {
        int col = m.typeKey % 8;
        int row = (m.typeKey / 8) % 3;
        double kx = -15.5 + col * 4.4;
        double ky = -4.2 + row * 3.4;
        p.setBrush(m.typeBeat ? QColor(96, 165, 250, int(185 * pulse)) : QColor(251, 146, 60, int(185 * pulse)));
        p.drawEllipse(QPointF(kx, ky), 2.1, 1.7);
    }
    p.restore();
}

/** @brief Draw one 3D floor-space toy ball (style 0 = yarn, 1 = tennis, 2 = jingle bell). */
void drawToyBall(QPainter &p, QPointF pos, QPointF speed, double z, double rollX, double rollY, int style) {
    (void)speed;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    double h = std::max(0.0, z);
    double heightScale = 1.0 + std::clamp(h * .0022, 0.0, .35);
    double r = 15.0 * heightScale;
    QPointF floorPt(pos.x(), pos.y() + 8.0);
    double shShrink = 1.0 / (1.0 + h * .009);
    int shAlpha = int(std::clamp(78.0 * shShrink, 18.0, 78.0));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, shAlpha));
    p.drawEllipse(floorPt, 14.5 * shShrink + 2.0, 5.5 * shShrink + 1.0);

    QPointF vis(pos.x(), pos.y() - h * .9075);
    const QString name = style == 1 ? QStringLiteral("ball_tennis")
                                    : (style == 2 ? QStringLiteral("ball_jingle") : QStringLiteral("ball_yarn"));
    p.translate(vis);
    p.rotate((rollX - rollY * .35) * 57.2958);
    drawSpriteCentered(p, spriteImage(name), QPointF(), r * 2.0, r * 2.0);
    p.restore();
}

/** @brief Draw the 3D-space yarn ball with ground shadow, height perspective, and rolling yarn wraps. */
void drawYarnBall(QPainter &p, const Motion &m) {
    drawToyBall(p, m.ball, m.speed, m.ballZ, m.ballRollX, m.ballRollY, 0);
}

/** @brief Draw the articulated character and transient reactions above its ears. */
void drawPet(QPainter &p, const QVariantMap &s, const Motion &m, double t) {
    p.setRenderHint(QPainter::Antialiasing);
    auto label = [&](QString text, double x, double y, int size, QColor color) {
        QFont font("Sans Serif");
        font.setBold(true);
        font.setPixelSize(size);
        QPainterPath path;
        path.addText(0, 0, font, text);
        path.translate(QPointF(x, y) - path.boundingRect().center());
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(color);
        p.drawPath(path);
        p.fillPath(path, color);
    };
    if (!m.movieActive && !s.value("buddy", true).toBool() && !s.value("freeRoam").toBool() && !m.playingYarn)
        drawMiniKeyboard(p, m, t);
    if (s.value("animal") == "picture")
        picture(p, s, m, t);
    else
        renderRig(p, s, m, t);
    if (t - m.voice < 1)
        label(s.value("word").toString().left(12), 0, -44, 10, Qt::black);
    else if (m.movieActive)
        return;
    else if (m.dizzy >= 0 && t - m.dizzy < 2.6)
        label("✦ ✧ ✦", 0, -28, 12, QColor("#eba619"));
    else if (m.modeBannerAt >= 0 && t - m.modeBannerAt < 1.5)
        label(m.modeBannerFree ? "Free roam" : "Follow mouse", 0, -46, 11,
              m.modeBannerFree ? QColor("#10b981") : QColor("#3b82f6"));
    else if (m.exclaimAt >= 0 && t - m.exclaimAt < 1.1) {
        double dt = t - m.exclaimAt;
        double pop = std::sin(std::min(1.0, dt / .18) * 1.5708);
        label("!", 0, -44 - 8 * pop, 16, QColor("#ef4972"));
    } else if (m.questionAt >= 0 && t - m.questionAt < 1.5) {
        double dt = t - m.questionAt;
        double side = m.questionSide ? 10 : -10;
        label("?", side, -45 - 4 * sin(dt * 4), 15, QColor("#3b82f6"));
    } else if (m.pettingHead)
        label("♥   ♥", 0, -42 - 3 * sin(t * 4), 11, QColor("#ef4972"));
    else if (m.bellyPlaying)
        label("♥", 0, -36 - 3 * sin(t * 6), 10, QColor("#fb7185"));
    else if (t - std::max({m.last, m.tap, m.roll, m.voice, m.typedAt, m.questionAt, m.exclaimAt}) >
                   (s.value("yarn").toBool() ? std::max(s.value("idle").toDouble(), 45.0)
                                             : s.value("idle").toDouble()) &&
               !m.held && std::hypot(m.catVel.x(), m.catVel.y()) < 8)
        label("z Z", 10, -14 - 4 * sin(t * 2), 10, Qt::black);
    else if (t - m.happy < 2)
        label("♥   ♥", 0, -42, 11, QColor("#ef4972"));
    else if (m.catResizeAt >= 0 && t - m.catResizeAt < 1.1)
        drawFloatingBadge(p, QPointF(0, -46), QString::number(m.catResizePx) + " px", QColor("#d97706"), 11);
    auto hero = s.value("hero").toString();
    if (hero != "none" && (t - m.tap < .55 || t - m.last < .14)) {
        static const QMap<QString, QString> glyph = {{"lightning", "ϟ"}, {"fire", "♦"},   {"ice", "❄"},
                                                     {"quake", "◆"},     {"shadow", "●"}, {"stars", "★"}};
        for (int i = 0; i < 7; ++i) {
            double a = i * 6.28 / 7 + t * 2, r = 35 + 9 * sin(t * 10 + i);
            label(glyph.value(hero), r * cos(a), r * sin(a), 12, QColor("#" + s.value("accent").toString()));
        }
    }
}

/** @brief Draw the companion cat and its transient mode/reaction badges. */
void drawCompanion(QPainter &p, const QVariantMap &s, const Motion &m, double t) {
    p.setRenderHint(QPainter::Antialiasing);
    auto label = [&](QString text, double x, double y, int size, QColor color) {
        QFont font("Sans Serif");
        font.setBold(true);
        font.setPixelSize(size);
        QPainterPath path;
        path.addText(0, 0, font, text);
        path.translate(QPointF(x, y) - path.boundingRect().center());
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(color);
        p.drawPath(path);
        p.fillPath(path, color);
    };
    renderCompanion(p, s, m, t);
    bool freeRoam = s.value("companionFreeRoam", false).toBool();
    if (t - m.voice < 1)
        label(s.value("word").toString().left(12), 0, -44, 10, Qt::black);
    else if (m.movieActive)
        return;
    else if (m.cat2BannerAt >= 0 && t - m.cat2BannerAt < 1.5)
        label(m.cat2BannerFree ? "Free roam" : "Follow mouse", 0, -46, 11,
              m.cat2BannerFree ? QColor("#10b981") : QColor("#3b82f6"));
    else if (!freeRoam && m.dizzy >= 0 && t - m.dizzy < 2.6)
        label("✦ ✧ ✦", 0, -28, 12, QColor("#eba619"));
    else if (!freeRoam && m.exclaimAt >= 0 && t - m.exclaimAt < 1.1) {
        double dt = t - m.exclaimAt;
        double pop = std::sin(std::min(1.0, dt / .18) * 1.5708);
        label("!", 0, -44 - 8 * pop, 16, QColor("#ef4972"));
    } else if (!freeRoam && m.questionAt >= 0 && t - m.questionAt < 1.5) {
        double dt = t - m.questionAt;
        double side = m.questionSide ? 10 : -10;
        label("?", side, -45 - 4 * sin(dt * 4), 15, QColor("#3b82f6"));
    } else if (!freeRoam &&
               t - std::max({m.last, m.tap, m.roll, m.voice, m.typedAt, m.questionAt, m.exclaimAt}) >
                   (s.value("yarn").toBool() ? std::max(s.value("idle").toDouble(), 45.0)
                                             : s.value("idle").toDouble()) &&
               !m.held && std::hypot(m.cat2Vel.x(), m.cat2Vel.y()) < 8)
        label("z Z", 10, -14 - 4 * sin(t * 2), 10, Qt::black);
    else if (!freeRoam && t - m.happy < 2)
        label("♥   ♥", 0, -42, 11, QColor("#ef4972"));
    else if (m.cat2ResizeAt >= 0 && t - m.cat2ResizeAt < 1.1)
        drawFloatingBadge(p, QPointF(0, -46), QString::number(m.cat2ResizePx) + " px", QColor("#d97706"), 11);
}

/** @brief Draw the boutique studio PC tower, mini succulent, mechanical keyboard, mouse, and coffee mug. */
void drawBuddyDeskBack(QPainter &p, const Motion &m, double bScale, double t) {
    if (!m.buddyReady)
        return;
    double idle = t - m.typedAt;
    bool typing = m.buddyAtDesk && m.typedAt >= 0 && idle < 2.2;
    double pulse = typing ? std::exp(-std::max(0.0, idle) * 14.0) : 0.0;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(m.buddyDesk.x(), m.buddyDesk.y());
    p.scale(bScale, bScale);

    // 1) Boutique Walnut SFF Desktop PC Tower
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 62));
    p.drawEllipse(QPointF(-72, 2.0), 21.0, 6.2);
    drawSpriteBottomCentered(p, spriteImage("desk_pc_tower"), QPointF(-72, 4.0), 54.0);

    // 2) Mini Ceramic Desk Succulent tucked beside the tower
    p.setBrush(QColor(25, 18, 14, 52));
    p.drawEllipse(QPointF(-48, -11.5), 7.8, 2.8);
    drawSpriteBottomCentered(p, spriteImage("desk_mini_succulent"), QPointF(-48, -11.0), 19.0);

    // 3) Artisan 65% Mechanical Keyboard right under Cat #2's front paws
    p.save();
    p.translate(-10, 6 + pulse * .6);
    p.setBrush(QColor(25, 18, 14, 64));
    p.drawEllipse(QPointF(0, 6.5), 21.5, 5.8);
    drawSpriteFitCentered(p, spriteImage("desk_mech_keyboard"), QPointF(0, 0), 48.0, 24.0);
    p.restore();

    // 4) Sculpted Cordless Pearl-Cream Wireless Mouse beside the keyboard
    p.setBrush(QColor(25, 18, 14, 58));
    p.drawEllipse(QPointF(15.2, 13.5), 6.2, 3.2);
    drawSpriteFitCentered(p, spriteImage("desk_wireless_mouse"), QPointF(15, 11), 15.0, 15.0);

    // 5) Hand-glazed Terracotta Coffee Mug with animated rising steam wisps
    p.setBrush(QColor(25, 18, 14, 58));
    p.drawEllipse(QPointF(24.0, 6.5), 6.5, 2.4);
    drawSpriteBottomCentered(p, spriteImage("desk_coffee_mug"), QPointF(24, 7), 15.0);
    for (int s = 0; s < 2; ++s) {
        double phase = t * 2.6 + s * 2.1;
        double sx = 22.8 + s * 2.4 + std::sin(phase) * 1.1;
        double rise = std::fmod(phase * 1.2, 4.5);
        int a = int(std::clamp((1.0 - rise / 4.5) * 145.0, 0.0, 145.0));
        QPainterPath wisp;
        wisp.moveTo(sx, -7.2 - rise * .5);
        wisp.cubicTo(sx - 1.3, -9.2 - rise * .7, sx + 1.3, -11.2 - rise * .8, sx, -13.2 - rise);
        p.setPen(QPen(QColor(255, 248, 236, a), 1.05, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(wisp);
    }

    p.restore();
}

/** @brief Draw the studio desktop monitor rear sprite, drag frame, and status badges. */
void drawBuddyDeskFront(QPainter &p, const Motion &m, double bScale, double t) {
    if (!m.buddyReady)
        return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(m.buddyDesk.x(), m.buddyDesk.y());
    p.scale(bScale, bScale);

    // Tight soft shadow under monitor stand base + rear studio monitor sprite
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 65));
    p.drawEllipse(QPointF(-42, 24.5), 16.0, 4.4);
    drawSpriteBottomCentered(p, spriteImage("desk_monitor_back"), QPointF(-42, 26.0), 48.0);

    // Subtle warm-gold dashed drag outline while repositioning the desk
    if (m.draggingDesk) {
        p.setPen(QPen(QColor(251, 191, 36, 200), 1.4, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(-94, -50, 128, 78), 8, 8);
    }
    p.restore();

    // Brief mode banner (right-click) or resize px badge (Alt+scroll) above Cat #2
    auto drawBadge = [&](const QString &text, QColor color) {
        p.save();
        QFont font("Sans Serif");
        font.setBold(true);
        font.setPixelSize(11);
        QPainterPath path;
        path.addText(0, 0, font, text);
        double bx = m.buddyPos.x();
        double by = m.buddyPos.y() - 62.0 * bScale;
        path.translate(QPointF(bx, by) - path.boundingRect().center());
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(color);
        p.drawPath(path);
        p.fillPath(path, color);
        p.restore();
    };
    if (m.buddyBannerAt >= 0 && t - m.buddyBannerAt < 1.5) {
        QString txt = m.buddyBannerMode == 1 ? QStringLiteral("Follow mouse")
                                             : (m.buddyBannerMode == 2 ? QStringLiteral("Let's play!")
                                                                       : QStringLiteral("Back to work!"));
        QColor col = m.buddyBannerMode == 1 ? QColor("#3b82f6")
                                            : (m.buddyBannerMode == 2 ? QColor("#10b981")
                                                                      : QColor("#d97706"));
        drawBadge(txt, col);
    } else if (m.buddyResizeAt >= 0 && t - m.buddyResizeAt < 1.1)
        drawBadge(QString::number(m.buddySizePx) + " px", QColor("#d97706"));
}

/** @brief Draw a cozy sprite poof cloud burst for prop pop-in and pop-out vanish. */
static void drawPuffDots(QPainter &p, QPointF center, double progress, double s) {
    if (progress <= 0.0 || progress >= 1.0)
        return;
    double d = (28.0 + 48.0 * progress) * s;
    p.save();
    p.setOpacity(std::clamp(1.0 - progress, 0.0, 1.0));
    p.translate(center + QPointF(0, -20.0 * s));
    p.rotate(progress * 18.0);
    drawSpriteCentered(p, spriteImage("puff_cloud"), QPointF(), d, d);
    p.restore();
}

/** @brief Draw a stealth stalking prop (cardboard box dropping in from above, or laser aim reticle). */
void drawStalkProp(QPainter &p, const StalkProp &prop, double t) {
    if (!prop.active || prop.kind <= 0)
        return;
    double age = std::max(0.0, t - prop.bornAt);
    double s = std::clamp(prop.scale, .45, 2.2);

    // Special screen-space tactical laser beam + rotating reticle sprite
    if (prop.kind == 5) {
        double fadeIn = std::clamp(age / .18, 0.0, 1.0);
        double fadeOut = prop.vanishAt >= 0 ? std::clamp(1.0 - (t - prop.vanishAt) / .24, 0.0, 1.0) : 1.0;
        double op = fadeIn * fadeOut;
        if (op <= .02)
            return;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(op);
        double lock = std::clamp(prop.wiggle, 0.0, 1.0);
        QPen laserPen(QColor(239, 68, 68, int(115 + 75 * lock)), 1.5, Qt::DashLine, Qt::RoundCap);
        laserPen.setDashPattern({5.0, 4.0});
        laserPen.setDashOffset(-t * 28.0);
        p.setPen(laserPen);
        p.drawLine(prop.aimFrom, prop.aimTo);
        double diam = 56.0 - 16.0 * lock + std::sin(t * 10.0) * 2.4;
        p.translate(prop.aimTo);
        p.rotate(t * (95.0 + 110.0 * lock));
        drawSpriteCentered(p, spriteImage("prop_aim_reticle"), QPointF(), diam, diam);
        p.restore();
        return;
    }

    if (prop.kind != 4)
        return;

    // Cardboard box drops in cleanly from above with a soft landing squash and dust puff.
    double dropY = 0.0;
    double sx = 1.0, sy = 1.0;
    if (age < .28) {
        double u = age / .28;
        if (u < .7) {
            double fall = u / .7;
            double ease = 1.0 - (1.0 - fall) * (1.0 - fall);
            dropY = -28.0 * s * (1.0 - ease);
        } else {
            double sq = (u - .7) / .3;
            double bump = std::sin(sq * 3.14159);
            sx = 1.0 + .12 * bump;
            sy = 1.0 - .10 * bump;
            drawPuffDots(p, prop.pos, sq, s * .78);
        }
    }
    double popScale = 1.0;
    if (prop.vanishAt >= 0) {
        double vu = std::clamp((t - prop.vanishAt) / .26, 0.0, 1.0);
        popScale = std::max(0.0, 1.0 - vu);
        drawPuffDots(p, prop.pos, vu, s);
    }
    if (popScale <= .04)
        return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(prop.pos);
    double lift = -4.5 * prop.creepLift * s;
    p.translate(0, lift + dropY);
    p.rotate(prop.wiggle * 3.8);
    p.scale(s * popScale * sx, s * popScale * sy);

    // Soft tight ground contact shadow beneath box
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, int(62 * std::clamp(1.0 + dropY / (42.0 * s), .35, 1.0))));
    double shY = 1.5 - (lift + dropY) / std::max(.1, s * popScale * sy);
    p.drawEllipse(QPointF(0, shY), 26.0, 6.2);
    drawSpriteBottomCentered(p, spriteImage(QStringLiteral("prop_cardboard_box")), QPointF(0, 3.0), 54.0);
    p.restore();
}

/** @brief Draw a pushable top-shelf prop (resting/wobbling on ledge, falling with spin, or poofing). */
void drawShelfProp(QPainter &p, const ShelfProp &prop, double t) {
    if (!prop.active)
        return;
    static const QString kNames[6] = {
        QStringLiteral("desk_coffee_mug"),
        QStringLiteral("desk_mini_succulent"),
        QStringLiteral("prop_cactus_pot"),
        QStringLiteral("movie_popcorn"),
        QStringLiteral("ball_jingle"),
        QStringLiteral("prop_bush_tree"),
    };
    static const double kHeights[6] = {26.0, 28.0, 32.0, 30.0, 22.0, 33.0};
    int idx = std::clamp(prop.kind, 0, 5);
    const QImage &img = spriteImage(kNames[idx]);
    double s = std::clamp(prop.scale, .45, 1.8);
    double h = kHeights[idx] * s;

    if (prop.state == ShelfProp::State::poofing) {
        double vu = std::clamp((t - prop.stateAt) / .38, 0.0, 1.0);
        drawPuffDots(p, prop.pos, vu, s * .95);
        double rem = std::max(0.0, 1.0 - vu);
        if (rem <= .04)
            return;
        p.save();
        p.setOpacity(rem);
        p.translate(prop.pos.x(), prop.pos.y() - h * .5);
        p.rotate(prop.angle);
        p.scale(rem, rem);
        drawSpriteFitCentered(p, img, QPointF(), h * 1.25, h);
        p.restore();
        return;
    }

    if (prop.state == ShelfProp::State::resting || prop.state == ShelfProp::State::wobbling) {
        double age = std::max(0.0, t - prop.bornAt);
        double fadeIn = std::clamp(age / .22, 0.0, 1.0);
        double dropOff = age < .32 ? (-10.0 * s * (1.0 - std::pow(age / .32, 0.6))) : 0.0;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(fadeIn);
        p.translate(prop.pos.x(), prop.pos.y() + dropOff);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(25, 18, 14, 58));
        p.drawEllipse(QPointF(0, 1.5 - dropOff), 11.5 * s, 3.6 * s);
        p.rotate(prop.angle);
        drawSpriteBottomCentered(p, img, QPointF(0, 2.0), h);
        p.restore();
        return;
    }

    // Falling or landed on the bottom floor.
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (prop.state == ShelfProp::State::landed) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(25, 18, 14, 58));
        p.drawEllipse(QPointF(prop.pos.x(), prop.pos.y() + 1.5), 14.0 * s, 4.2 * s);
    }
    p.translate(prop.pos.x(), prop.pos.y() - h * .5);
    p.rotate(prop.angle);
    drawSpriteFitCentered(p, img, QPointF(), h * 1.25, h);
    p.restore();
}

/** @brief True when the center of pond_basin.png is transparent (v2 hollow stone rim). */
static bool pondBasinHasHollowCenter(const QImage &basin) {
    if (basin.isNull() || basin.width() < 20 || basin.height() < 20)
        return true;
    static qint64 cachedKey = 0;
    static bool cachedHollow = true;
    if (basin.cacheKey() == cachedKey)
        return cachedHollow;
    int cx = basin.width() / 2;
    int cy = basin.height() / 2;
    int clearCount = 0;
    int total = 0;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int x = std::clamp(cx + dx * 3, 0, basin.width() - 1);
            int y = std::clamp(cy + dy * 3, 0, basin.height() - 1);
            if (qAlpha(basin.pixel(x, y)) < 40)
                clearCount++;
            total++;
        }
    }
    cachedKey = basin.cacheKey();
    cachedHollow = clearCount * 2 >= total;
    return cachedHollow;
}

/** @brief Draw one top-down koi sprite facing +X with swimming flex and subtle water wake. */
static void drawKoiFish(QPainter &p, const KoiFish &f, double t) {
    (void)t;
    static const QString kNames[4] = {
        QStringLiteral("koi_kohaku"),
        QStringLiteral("koi_yamabuki"),
        QStringLiteral("koi_showa"),
        QStringLiteral("koi_asagi"),
    };
    double wagDeg = std::sin(f.tailPhase) * 6.5;
    double flex = std::sin(f.tailPhase) * 0.045;
    double wakeAlpha = std::clamp(48.0 + f.speed * 0.65, 52.0, 125.0);
    p.save();
    p.translate(f.x, f.y);
    p.rotate(f.heading * 57.29578 + wagDeg);
    p.scale(f.size * (1.0 + flex), f.size * (1.0 - flex));
    p.setPen(QPen(QColor(232, 255, 252, int(wakeAlpha)), 1.35, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    double sway = std::sin(f.tailPhase * 0.9) * 1.1;
    p.drawLine(QPointF(-15.0, -3.0 + sway * .4), QPointF(-24.0, -7.2 + sway));
    p.drawLine(QPointF(-15.0, 3.0 + sway * .4), QPointF(-24.0, 7.2 + sway));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(18, 56, 66, 52));
    p.drawEllipse(QPointF(0, 3.0), 14.5, 5.2);
    drawSpriteFitCentered(p, spriteImage(kNames[std::abs(f.colorKind) % 4]), QPointF(0, 0), 38.0, 26.0);
    p.restore();
}

/** @brief Draw drifting translucent caustic ribbons and sunlit surface glint arcs inside the water clip. */
static void drawAnimatedWaterFX(QPainter &p, double rx, double ry, double t, double strength) {
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 4; ++i) {
        double phase = t * (0.48 + i * 0.11) + i * 1.65;
        double ox = std::sin(phase) * rx * 0.34;
        double oy = std::cos(phase * 0.82 + i) * ry * 0.28;
        double cw = rx * (0.58 - i * 0.06) + std::sin(t * 1.1 + i) * 5.0;
        double ch = ry * (0.17 + (i % 2) * 0.05) + std::cos(t * 0.9 + i * 1.3) * 2.2;
        p.save();
        p.translate(ox, oy);
        p.rotate(-14.0 + std::sin(t * 0.55 + i) * 9.0);
        int ca = int(std::clamp((34.0 + 14.0 * std::sin(t * 1.4 + i * 2.1)) * strength, 10.0, 58.0));
        p.setBrush(QColor(225, 255, 250, ca));
        p.drawEllipse(QPointF(0, 0), cw * 0.5, ch * 0.5);
        p.restore();
    }
    for (int i = 0; i < 5; ++i) {
        double u = t * (0.85 + i * 0.12) + i * 1.7;
        double gx = std::sin(u) * rx * 0.54;
        double gy = std::cos(u * 0.77 + i * 0.9) * ry * 0.44;
        double halfLen = 6.5 + 3.5 * std::sin(t * 1.8 + i * 1.4);
        int ga = int(std::clamp((115.0 + 65.0 * std::sin(t * 2.1 + i * 1.9)) * strength, 24.0, 195.0));
        p.setPen(QPen(QColor(240, 255, 253, ga), 1.65, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(gx - halfLen, gy), QPointF(gx + halfLen, gy + std::sin(u * 1.2) * 1.2));
    }
}

/** @brief Draw a lively pouring stream and pulsing impact foam cluster for the bamboo spout. */
static void drawAnimatedSpoutStream(QPainter &p, double bw, double bh, double rx, double ry, double t,
                                    bool fullStream) {
    QPointF top = fullStream ? QPointF(bw * 0.175, -bh * 0.225) : QPointF(rx * .56, -ry * .74);
    QPointF hit = fullStream ? QPointF(rx * 0.31, -ry * 0.23) : QPointF(rx * .42, -ry * .34);
    if (fullStream) {
        QPainterPath ribbon;
        double sway = std::sin(t * 7.2) * 1.4;
        ribbon.moveTo(top);
        ribbon.quadTo(QPointF((top.x() + hit.x()) * .5 - 3.5 + sway, (top.y() + hit.y()) * .5 - 4.0), hit);
        p.setPen(QPen(QColor(196, 248, 245, 195), 4.6, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(ribbon);
        p.setPen(QPen(QColor(248, 255, 254, 215), 2.1, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(ribbon);
    }
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i) {
        double u = std::fmod(t * 2.6 + i / 3.0, 1.0);
        double px = top.x() + (hit.x() - top.x()) * u - std::sin(u * 3.14159) * 3.2;
        double py = top.y() + (hit.y() - top.y()) * u - std::sin(u * 3.14159) * 2.6;
        p.setBrush(QColor(245, 255, 255, int((1.0 - 0.35 * u) * (fullStream ? 220 : 185))));
        p.drawEllipse(QPointF(px, py), fullStream ? 2.1 : 1.7, fullStream ? 2.8 : 2.2);
    }
    double pulse = 1.0 + 0.18 * std::sin(t * 8.5);
    p.setBrush(QColor(242, 255, 254, fullStream ? 205 : 150));
    p.drawEllipse(hit, 7.2 * pulse, 3.1 * pulse);
    p.setBrush(QColor(255, 255, 255, fullStream ? 230 : 175));
    p.drawEllipse(hit + QPointF(-2.2, -0.5), 3.4 * pulse, 1.7 * pulse);
    p.drawEllipse(hit + QPointF(3.6, 0.4), 2.3 * (2.0 - pulse), 1.3 * (2.0 - pulse));
}

/** @brief Draw the koi pond with live animated water, caustics, koi wakes, spout flow, and bobbing lily pads. */
void drawKoiPond(QPainter &p, const KoiPond &pond, double t) {
    if (!pond.active)
        return;
    double fadeIn = pond.persistent ? 1.0 : std::clamp((t - pond.bornAt) / .45, 0.0, 1.0);
    double fadeOut = (!pond.persistent && pond.fadeOutAt >= 0)
                         ? std::clamp(1.0 - (t - pond.fadeOutAt) / .80, 0.0, 1.0)
                         : 1.0;
    double op = fadeIn * fadeOut;
    if (op <= .02)
        return;

    double rx = pond.rx, ry = pond.ry;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(op);
    p.translate(pond.pos);
    p.scale(pond.scale, pond.scale);

    // Subtle soft ground shadow ellipse beneath outer stone ring
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(22, 16, 12, 54));
    p.drawEllipse(QPointF(0, 7.0), rx + 26.0, ry + 16.0);

    const QImage basin = spriteImage(QStringLiteral("pond_basin"));
    const bool hollow = pondBasinHasHollowCenter(basin);
    const double bw = rx * 2.95;
    const double bh = (!basin.isNull() && basin.width() > 0)
                          ? (bw * double(basin.height()) / double(basin.width()))
                          : (ry * 3.1);

    if (hollow) {
        // v2 hollow stone rim: render clean flat-matte living water beneath the stone ring
        QPainterPath water;
        water.addEllipse(QPointF(0, 0.0), bw * 0.395, bh * 0.305);
        p.save();
        p.setClipPath(water);
        double breathe = 0.03 * std::sin(t * 0.9);
        QRadialGradient wg(QPointF(-rx * (0.28 - breathe), -ry * 0.24), rx * 1.15);
        wg.setColorAt(0.0, QColor("#72DFD5"));
        wg.setColorAt(0.58, QColor("#43BDB8"));
        wg.setColorAt(1.0, QColor("#298990"));
        p.setPen(Qt::NoPen);
        p.setBrush(wg);
        p.drawEllipse(QPointF(0, 0.0), bw * 0.405, bh * 0.315);

        // Smooth flat submerged river pebbles with gentle water refraction drift
        struct Pebble {
            double x, y, rw, rh, rot;
            const char *hex;
        };
        static const Pebble kPebbles[7] = {
            {-0.52, 0.20, 14.0, 9.0, -10.0, "#317E86"},
            {-0.18, 0.42, 18.0, 10.5, 8.0, "#2F7A82"},
            {0.22, 0.36, 12.5, 8.0, -18.0, "#3A888E"},
            {0.50, 0.14, 15.0, 9.5, 14.0, "#327D84"},
            {-0.08, -0.18, 16.0, 9.5, -6.0, "#3E8E93"},
            {0.26, -0.36, 11.5, 7.5, 22.0, "#348086"},
            {-0.42, -0.28, 12.0, 7.0, 11.0, "#3A878D"},
        };
        for (int i = 0; i < 7; ++i) {
            const auto &pb = kPebbles[i];
            double wx = std::sin(t * 1.4 + i * 1.1) * 1.1;
            double wy = std::cos(t * 1.2 + i * 0.9) * 0.7;
            p.save();
            p.translate(pb.x * rx + wx, pb.y * ry + wy);
            p.rotate(pb.rot);
            QColor col(pb.hex);
            col.setAlpha(115);
            p.setBrush(col);
            p.drawEllipse(QPointF(), pb.rw, pb.rh);
            p.restore();
        }

        drawAnimatedWaterFX(p, rx, ry, t, 1.0);

        // Subtle inner bank depth shadow along upper stone edge
        p.setPen(QPen(QColor(22, 74, 84, 78), 7.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(0, 2.5), bw * 0.39, bh * 0.295);

        for (const auto &f : pond.fish)
            drawKoiFish(p, f, t);

        p.restore();

        if (!basin.isNull() && basin.width() > 0)
            drawSpriteCentered(p, basin, QPointF(0, 0.0), bw, bh);
        drawAnimatedSpoutStream(p, bw, bh, rx, ry, t, true);
    } else {
        // v1 opaque pond_basin: keep stones/pebbles visible and animate living water & spout above
        if (!basin.isNull() && basin.width() > 0)
            drawSpriteCentered(p, basin, QPointF(0, -5.0), bw, bh);
        QPainterPath water;
        water.addEllipse(QPointF(0, 2.0), rx * .94, ry * .88);
        p.save();
        p.setClipPath(water);
        drawAnimatedWaterFX(p, rx, ry, t, 0.72);
        for (const auto &f : pond.fish)
            drawKoiFish(p, f, t);
        p.restore();
        drawAnimatedSpoutStream(p, bw, bh, rx, ry, t, false);
    }

    // Gently bobbing & swaying floating lily pads and pink lotus blossom
    const QImage surface = spriteImage(QStringLiteral("pond_surface"));
    if (!surface.isNull() && surface.width() > 0) {
        double sw = hollow ? (bw * 0.66) : (rx * 2.15);
        double sh = sw * double(surface.height()) / double(surface.width());
        p.save();
        p.translate(std::sin(t * 1.15) * 1.6, std::cos(t * 1.45) * 1.1);
        p.rotate(std::sin(t * 0.85) * 0.9);
        drawSpriteCentered(p, surface, QPointF(0, hollow ? 1.0 : -2.0), sw, sh);
        p.restore();
    }

    p.restore();
}

/** @brief Draw foreground crisp ripple rings, ripple sprites, splash crown bursts, resize badge, and drag outline. */
void drawKoiPondSplashes(QPainter &p, const KoiPond &pond, double t, bool dragging, int resizePct) {
    if (!pond.active)
        return;
    double fadeIn = pond.persistent ? 1.0 : std::clamp((t - pond.bornAt) / .45, 0.0, 1.0);
    double fadeOut = (!pond.persistent && pond.fadeOutAt >= 0)
                         ? std::clamp(1.0 - (t - pond.fadeOutAt) / .80, 0.0, 1.0)
                         : 1.0;
    double op = fadeIn * fadeOut;
    if (op <= .02)
        return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(op);
    p.translate(pond.pos);
    p.scale(pond.scale, pond.scale);

    QPainterPath water;
    water.addEllipse(QPointF(0, 0.0), pond.rx * 1.00, pond.ry * 0.80);
    p.save();
    p.setClipPath(water);
    // Crisp smooth expanding aqua-white concentric rings for ambient spout, fish wake, and splashes
    for (const auto &rp : pond.ripples) {
        double age = t - rp.bornAt;
        if (rp.bornAt < 0 || age < 0 || age > 1.25)
            continue;
        double u = age / 1.25;
        double ease = 1.0 - (1.0 - u) * (1.0 - u);
        double rr = 4.0 + rp.maxR * ease;
        double fade = (1.0 - u) * (rp.splash ? 0.88 : 0.62);
        p.setOpacity(op * fade);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(238, 255, 253, 220), rp.splash ? 1.9 : 1.35));
        p.drawEllipse(QPointF(rp.x, rp.y), rr, rr * 0.56);
        if (u > 0.16 && rp.maxR >= 20.0) {
            double rr2 = rr * 0.64;
            p.setPen(QPen(QColor(214, 248, 246, 175), 1.05));
            p.drawEllipse(QPointF(rp.x, rp.y), rr2, rr2 * 0.56);
        }
    }

    // Expanding ripple sprite overlay for richer paw splashes
    const QImage rippleImg = spriteImage(QStringLiteral("water_ripple"));
    if (!rippleImg.isNull() && rippleImg.width() > 0) {
        for (const auto &rp : pond.ripples) {
            double age = t - rp.bornAt;
            if (!rp.splash || rp.bornAt < 0 || age < 0 || age > 1.15)
                continue;
            double u = age / 1.15;
            double rw = 22.0 + (rp.maxR * 2.7 - 22.0) * u;
            double rh = rw * double(rippleImg.height()) / double(rippleImg.width());
            p.setOpacity(op * (1.0 - u) * .72);
            drawSpriteCentered(p, rippleImg, QPointF(rp.x, rp.y), rw, rh);
        }
    }
    p.restore();

    // Playful sparkling water splash crown bursts above the water surface
    const QImage splashImg = spriteImage(QStringLiteral("water_splash"));
    if (!splashImg.isNull() && splashImg.width() > 0) {
        for (const auto &rp : pond.ripples) {
            double age = t - rp.bornAt;
            if (!rp.splash || rp.bornAt < 0 || age < 0 || age > .52)
                continue;
            double u = age / .52;
            double sw = 18.0 + 28.0 * std::sin(std::min(1.0, u * 1.15) * 1.5708);
            double sh = sw * double(splashImg.height()) / double(splashImg.width());
            double lift = std::sin(u * 3.14159) * 5.0;
            p.setOpacity(op * std::max(0.0, 1.0 - u * u));
            drawSpriteBottomCentered(p, splashImg, QPointF(rp.x, rp.y + 4.0 - lift), sh);
        }
    }

    p.setOpacity(op);
    // Warm-gold dashed ellipse while dragging the pond to a new spot
    if (dragging) {
        p.setPen(QPen(QColor(251, 191, 36, 210), 1.6, Qt::DashLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(0, 0), pond.rx + 28.0, pond.ry + 18.0);
    }
    if (resizePct > 0) {
        double invS = 1.0 / std::max(.3, pond.scale);
        p.save();
        p.translate(0, -pond.ry - 26.0);
        p.scale(invS, invS);
        QFont font("Sans Serif");
        font.setBold(true);
        font.setPixelSize(11);
        QPainterPath path;
        path.addText(0, 0, font, QString::number(resizePct) + "%");
        path.translate(-path.boundingRect().center());
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor("#d97706"));
        p.drawPath(path);
        p.fillPath(path, QColor("#d97706"));
        p.restore();
    }
    p.restore();
}

/** @brief Draw the painted mini movie popcorn bucket sprite beside the movie-watching cats. */
void drawMoviePopcorn(QPainter &p, QPointF pos, double scale, double t, double opacity) {
    if (opacity <= .02)
        return;
    double s = std::clamp(scale, .4, 2.2);
    double bob = std::sin(t * 1.4) * .35;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(std::clamp(opacity, 0.0, 1.0));
    p.translate(pos);
    p.scale(s, s);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 62));
    p.drawEllipse(QPointF(0, 1.8), 13.5, 4.0);
    drawSpriteBottomCentered(p, spriteImage(QStringLiteral("movie_popcorn")), QPointF(0, 3.0 + bob), 36.0);
    p.restore();
}

/** @brief Draw crisp soft-paw comic impact spokes and subtle swoosh arcs during play-fight swats. */
void drawPlayFightFX(QPainter &p, const Motion &m, double t) {
    double age = t - m.playFight.lastSwatAt;
    if (m.playFight.lastSwatAt < 0.0 || age < 0.0 || age >= 0.28)
        return;
    double u = age / 0.28;
    double alpha = (1.0 - u) * (1.0 - u * 0.35);
    double rIn = 6.0 + u * 8.0;
    double rOut = 15.0 + u * 16.0;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(std::clamp(alpha, 0.0, 1.0));
    p.translate(m.playFight.swatPopPos);
    p.rotate(double(m.playFight.swatBeat) * 0.65);

    // Subtle soft white-and-gold 4-spoke star burst
    for (int i = 0; i < 4; ++i) {
        double a = i * (3.14159265358979 / 2.0) + 0.35;
        QPointF p0(std::cos(a) * rIn, std::sin(a) * rIn);
        QPointF p1(std::cos(a) * rOut, std::sin(a) * rOut);
        p.setPen(QPen(QColor("#FFF8EE"), 3.4 * (1.0 - 0.35 * u), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(p0, p1);
        p.setPen(QPen(QColor("#FBBF24"), 1.6 * (1.0 - 0.3 * u), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(p0, p1);
    }

    // Two playful curved motion swoosh arcs
    p.setBrush(Qt::NoBrush);
    double arcR = 16.0 + u * 10.0;
    p.setPen(QPen(QColor(255, 248, 238, 190), 2.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(-arcR, -arcR, arcR * 2.0, arcR * 2.0), 30 * 16, 65 * 16);
    p.drawArc(QRectF(-arcR, -arcR, arcR * 2.0, arcR * 2.0), 210 * 16, 65 * 16);
    p.restore();
}
