#include "rig.h"
#include <QLinearGradient>
#include <QPainterPath>
#include <QPixmapCache>
#include <QRadialGradient>
#include <cmath>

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
    p.rotate(dir * 9.0);
    p.scale(k, k * (.85 + .15 * k));
    p.setOpacity(k);
    // Ground shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 75));
    p.drawRoundedRect(QRectF(-21.5, -5.0, 44.0, 16.0), 3.0, 3.0);
    // Keyboard chassis
    p.setPen(QPen(QColor("#171923"), 1.0));
    p.setBrush(QColor("#2c3140"));
    p.drawRoundedRect(QRectF(-22.0, -7.5, 44.0, 15.0), 2.8, 2.8);
    // Subtle top edge highlight
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#40475c"));
    p.drawRoundedRect(QRectF(-20.8, -6.5, 41.6, 2.0), 1.0, 1.0);
    // Three rows of tiny keys with one active glowing keycap matching the tap.
    const int cols[3] = {8, 7, 5};
    const double widths[3] = {4.2, 4.6, 6.2};
    int keyIdx = 0;
    for (int r = 0; r < 3; ++r) {
        double kw = widths[r];
        double gap = 1.0;
        double rowW = cols[r] * kw + (cols[r] - 1) * gap;
        double x0 = -rowW * .5;
        double y = -5.0 + r * 3.8;
        for (int c = 0; c < cols[r]; ++c) {
            bool lit = (keyIdx == (m.typeKey % 20)) && pulse > .18;
            if (r == 2 && c == 2) {
                // Spacebar
                double sw = kw + 5.0;
                p.setBrush(lit ? QColor("#fbbf24") : QColor("#dfe3ee"));
                p.drawRoundedRect(QRectF(x0 - 2.5, y + (lit ? .5 : 0.0), sw, 2.6), .8, .8);
                x0 += kw + gap;
            } else {
                p.setBrush(lit ? (m.typeBeat ? QColor("#60a5fa") : QColor("#fb7185")) : QColor("#eef1f7"));
                p.drawRoundedRect(QRectF(x0, y + (lit ? .5 : 0.0), kw, 2.6), .7, .7);
                x0 += kw + gap;
            }
            keyIdx++;
        }
    }
    p.restore();
}

/** @brief Draw one 3D floor-space toy ball (style 0 = pink yarn ball, 1 = lime-green tennis ball). */
void drawToyBall(QPainter &p, QPointF pos, QPointF speed, double z, double rollX, double rollY, int style) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    double h = std::max(0.0, z);
    double heightScale = 1.0 + std::clamp(h * .0022, 0.0, .35);
    double r = 13.5 * heightScale;
    QPointF floorPt(pos.x(), pos.y() + 8.0);
    double shShrink = 1.0 / (1.0 + h * .009);
    int shAlpha = int(std::clamp(78.0 * shShrink, 18.0, 78.0));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, shAlpha));
    p.drawEllipse(floorPt, 14.0 * shShrink + 2.0, 5.5 * shShrink + 1.0);

    QPointF vis(pos.x(), pos.y() - h * .9075);
    double spd = std::hypot(speed.x(), speed.y());
    if (style == 0 && spd > 40.0 && h < 10.0) {
        double ux = speed.x() / spd;
        double uy = speed.y() / spd;
        QPointF tail0 = vis - QPointF(ux, uy) * (r * .7);
        QPointF tail1 = vis - QPointF(ux, uy) * (r + 16.0);
        QPointF perp(-uy, ux);
        QPainterPath strand;
        strand.moveTo(tail0);
        strand.cubicTo(tail0 + perp * 6.0 - QPointF(ux, uy) * 6.0,
                       tail1 - perp * 5.0 + QPointF(ux, uy) * 4.0, tail1);
        p.setPen(QPen(QColor("#c9466e"), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(strand);
    }

    // 3D shaded sphere
    QRadialGradient grad(vis + QPointF(-r * .36, -r * .38), r * 1.45);
    if (style == 1) {
        grad.setColorAt(0.0, QColor("#e3fa70"));
        grad.setColorAt(0.42, QColor("#a8d924"));
        grad.setColorAt(1.0, QColor("#5c7f12"));
        p.setPen(QPen(QColor("#3f5c0a"), 1.3));
    } else {
        grad.setColorAt(0.0, QColor("#ffd0de"));
        grad.setColorAt(0.38, QColor("#ff6f96"));
        grad.setColorAt(1.0, QColor("#9e284b"));
        p.setPen(QPen(QColor("#6e1933"), 1.3));
    }
    p.setBrush(grad);
    p.drawEllipse(vis, r, r);

    QPainterPath clip;
    clip.addEllipse(vis, r - .8, r - .8);
    p.save();
    p.setClipPath(clip);
    p.translate(vis);
    double rollMag = std::hypot(rollX, rollY);
    double tilt = std::atan2(rollY, rollX);
    if (style == 1) {
        // Rotating curved white tennis-ball seams
        p.rotate(tilt * 57.2958);
        double shift = std::sin(rollMag * 1.45) * (r * .28);
        p.setPen(QPen(QColor(252, 255, 240, 220), 2.1, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(-r * .92 + shift, 0), r * .70, r * .92);
        p.drawEllipse(QPointF(r * .92 + shift, 0), r * .70, r * .92);
    } else {
        // Clipped rolling yarn wrap arcs inside the sphere
        p.setPen(QPen(QColor(135, 36, 68, 175), 1.35, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        for (int band = 0; band < 3; ++band) {
            p.save();
            p.rotate((tilt + band * 1.05) * 57.2958);
            for (int i = -1; i <= 1; ++i) {
                double shift = std::fmod(rollMag * 6.0 + i * 7.5 + band * 2.5, r * 2.0) - r;
                p.drawEllipse(QPointF(shift * .55, 0), r * .48, r * 1.05);
            }
            p.restore();
        }
    }
    p.restore();

    // Soft top-left specular dot
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, style == 1 ? 135 : 165));
    p.drawEllipse(vis + QPointF(-r * .35, -r * .36), r * .22, r * .15);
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
    if (!s.value("buddy", true).toBool() && !s.value("freeRoam").toBool() && !m.playingYarn)
        drawMiniKeyboard(p, m, t);
    if (s.value("animal") == "picture")
        picture(p, s, m, t);
    else
        renderRig(p, s, m, t);
    if (t - m.voice < 1)
        label(s.value("word").toString().left(12), 0, -44, 10, Qt::black);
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

/** @brief Draw the boutique studio PC tower, artisan mechanical keyboard, wireless mouse, and coffee mug. */
void drawBuddyDeskBack(QPainter &p, const Motion &m, double bScale, double t) {
    if (!m.buddyReady)
        return;
    double idle = t - m.typedAt;
    bool typing = m.buddyAtDesk && m.typedAt >= 0 && idle < 2.2;
    double pulse = typing ? std::exp(-std::max(0.0, idle) * 14.0) : 0.0;
    const QColor ink("#26211e");

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(m.buddyDesk.x(), m.buddyDesk.y());
    p.scale(bScale, bScale);

    // 1) Boutique SFF Desktop PC Tower (Fractal North style: walnut slats + warm cream steel + warm amber glow)
    p.save();
    p.translate(-70, -18);
    // Tight soft contact shadow directly beneath feet
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 65));
    p.drawRoundedRect(QRectF(-14.5, 18.2, 30.0, 5.4), 2.7, 2.7);
    // Machined warm-brass feet
    p.setPen(QPen(ink, .6));
    p.setBrush(QColor("#b5986e"));
    p.drawRoundedRect(QRectF(-11.4, 17.6, 4.4, 2.4), .9, .9);
    p.drawRoundedRect(QRectF(7.2, 17.6, 4.4, 2.4), .9, .9);

    // Isometric chassis polygons
    QPolygonF sideFace;
    sideFace << QPointF(-2.5, -20.5) << QPointF(14.0, -18.2) << QPointF(14.0, 18.4) << QPointF(-2.5, 18.8);
    QPolygonF frontFace;
    frontFace << QPointF(-13.8, -18.4) << QPointF(-2.5, -20.5) << QPointF(-2.5, 18.8) << QPointF(-13.8, 17.1);
    QPolygonF topFace;
    topFace << QPointF(-13.8, -18.4) << QPointF(-2.5, -20.5) << QPointF(14.0, -18.2) << QPointF(2.7, -16.4);

    QLinearGradient sideGrad(-2.5, -20.0, 14.0, 19.0);
    sideGrad.setColorAt(0.0, QColor("#ebe5da"));
    sideGrad.setColorAt(1.0, QColor("#c7beb1"));
    p.setPen(QPen(ink, 1.05, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(sideGrad);
    p.drawPolygon(sideFace);

    QLinearGradient frontGrad(-13.8, -19.0, -2.5, 18.5);
    frontGrad.setColorAt(0.0, QColor("#7c4d32"));
    frontGrad.setColorAt(1.0, QColor("#56321e"));
    p.setBrush(frontGrad);
    p.drawPolygon(frontFace);

    QLinearGradient topGrad(-13.8, -20.5, 14.0, -16.4);
    topGrad.setColorAt(0.0, QColor("#f4efe6"));
    topGrad.setColorAt(1.0, QColor("#ddd5c8"));
    p.setBrush(topGrad);
    p.drawPolygon(topFace);

    // 5 crisp vertical walnut wood slats across the front intake
    for (int i = 0; i < 5; ++i) {
        double u = (i + .65) / 5.3;
        double sx = -13.2 + u * 10.1;
        double yTop = -17.6 - u * 1.9;
        double yBot = 16.4 + u * 1.6;
        p.setPen(QPen(QColor("#3b2012"), .95, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(sx - .65, yTop), QPointF(sx - .65, yBot));
        p.setPen(QPen(QColor("#9e6847"), 1.05, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(sx + .25, yTop + .2), QPointF(sx + .25, yBot - .2));
    }

    // Brushed brass top I/O accent strip & warm amber power LED
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#c7a675"));
    p.drawRoundedRect(QRectF(-10.8, -18.7, 7.6, 1.3), .6, .6);
    int ledA = typing ? 255 : (m.buddyAtDesk ? 205 : 105);
    p.setBrush(QColor(251, 191, 36, ledA));
    p.drawEllipse(QPointF(-3.2, -18.1), 1.3, 1.1);

    // Recessed smoked-dark mesh/glass side window with two warm-amber internal fans
    p.setPen(QPen(ink, .8));
    p.setBrush(QColor("#262220"));
    p.drawRoundedRect(QRectF(0.2, -13.8, 11.4, 28.0), 1.8, 1.8);
    QColor fanRing(245, 173, 92, typing ? 200 : (m.buddyAtDesk ? 140 : 65));
    QColor fanGlow(251, 191, 36, typing ? 58 : (m.buddyAtDesk ? 30 : 12));
    for (double fy : {-6.2, 6.2}) {
        p.setPen(QPen(fanRing, 1.2));
        p.setBrush(fanGlow);
        p.drawEllipse(QPointF(5.9, fy), 4.1, 4.5);
        p.setPen(Qt::NoPen);
        p.setBrush(fanRing);
        p.drawEllipse(QPointF(5.9, fy), 1.2, 1.3);
    }
    p.restore();

    // 2) Custom Boutique 3D Mechanical Keyboard right under Cat #2's front paws
    p.save();
    p.translate(-11, 4);
    p.rotate(14.0);
    // Tight soft shadow directly underneath
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 68));
    p.drawRoundedRect(QRectF(-20.0, -4.6, 41.2, 15.2), 3.0, 3.0);
    // Shaded lower aluminum chassis lip (3D thickness)
    p.setPen(QPen(ink, .95));
    p.setBrush(QColor("#9e9487"));
    p.drawRoundedRect(QRectF(-20.6, -5.6, 41.2, 14.0), 2.8, 2.8);
    // Warm-cream top deck gradient
    QLinearGradient deckGrad(-20.6, -7.8, 20.6, 6.4);
    deckGrad.setColorAt(0.0, QColor("#efeae0"));
    deckGrad.setColorAt(1.0, QColor("#d9d1c4"));
    p.setBrush(deckGrad);
    p.drawRoundedRect(QRectF(-20.6, -7.8, 41.2, 13.8), 2.6, 2.6);

    // Artisan keycap colorway: terracotta ESC, warm sage-taupe modifiers, ivory alphas, honey-amber Enter/Space
    const int cols[3] = {8, 7, 5};
    const double widths[3] = {3.75, 4.15, 5.55};
    int keyIdx = 0;
    for (int r = 0; r < 3; ++r) {
        double kw = widths[r];
        double gap = .95;
        double rowW = cols[r] * kw + (cols[r] - 1) * gap;
        double x0 = -rowW * .5;
        double y = -5.7 + r * 3.55;
        for (int c = 0; c < cols[r]; ++c) {
            bool lit = typing && (keyIdx == (m.typeKey % 20)) && pulse > .18;
            bool isEsc = (r == 0 && c == 0);
            bool isEnter = (r == 1 && c == cols[r] - 1);
            bool isSpace = (r == 2 && c == 2);
            bool isMod = (c == 0 || c == cols[r] - 1);
            QColor capCol = QColor("#fcf9f2");
            if (isEsc)
                capCol = QColor("#e86f5c");
            else if (isEnter || isSpace)
                capCol = QColor("#eab354");
            else if (isMod)
                capCol = QColor("#b7aea0");
            if (lit)
                capCol = QColor("#ffe09e");
            double wDraw = isSpace ? (kw + 4.0) : kw;
            double xDraw = isSpace ? (x0 - 2.0) : x0;
            p.setPen(QPen(QColor(38, 33, 30, 85), .45));
            p.setBrush(capCol);
            p.drawRoundedRect(QRectF(xDraw, y + (lit ? .5 : 0.0), wDraw, 2.55), .65, .65);
            x0 += kw + gap;
            keyIdx++;
        }
    }
    p.restore();

    // 3) Sculpted Wireless Pearl-Cream Mouse beside the keyboard (cordless!)
    p.save();
    p.translate(14, 11);
    p.rotate(14.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 64));
    p.drawEllipse(QPointF(.4, 1.5), 4.7, 6.2);
    QRadialGradient mouseGrad(-1.6, -2.2, 8.2);
    mouseGrad.setColorAt(0.0, QColor("#fbf8f2"));
    mouseGrad.setColorAt(1.0, QColor("#cbc2b5"));
    p.setPen(QPen(ink, .9));
    p.setBrush(mouseGrad);
    p.drawEllipse(QPointF(0, 0), 4.5, 6.1);
    // Subtle button split seam
    p.setPen(QPen(QColor(38, 33, 30, 95), .6));
    p.drawLine(QPointF(0, -5.8), QPointF(0, -1.0));
    p.drawLine(QPointF(-4.2, -0.8), QPointF(4.2, -0.8));
    // Warm walnut-amber scroll wheel
    p.setPen(Qt::NoPen);
    p.setBrush(typing ? QColor("#eab354") : QColor("#7c4d32"));
    p.drawRoundedRect(QRectF(-.75, -4.3, 1.5, 2.8), .65, .65);
    p.restore();

    // 4) Tiny Cozy Terracotta Coffee Mug with animated rising steam wisps
    p.save();
    p.translate(23, 3);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 62));
    p.drawEllipse(QPointF(.5, 4.8), 4.8, 2.1);
    // Miniature handle on right side
    p.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(1.6, -1.9, 4.4, 4.2), -85 * 16, 175 * 16);
    p.setPen(QPen(QColor("#c45c42"), 1.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(1.6, -1.9, 4.4, 4.2), -85 * 16, 175 * 16);
    // Shaded terracotta cylinder body
    QLinearGradient mugGrad(-4.0, -3.0, 4.0, 4.0);
    mugGrad.setColorAt(0.0, QColor("#df7356"));
    mugGrad.setColorAt(1.0, QColor("#a84730"));
    p.setPen(QPen(ink, .9));
    p.setBrush(mugGrad);
    p.drawRoundedRect(QRectF(-4.0, -3.6, 8.0, 8.2), 2.1, 2.1);
    // Rim & rich espresso oval
    p.setBrush(QColor("#f3e8dc"));
    p.drawEllipse(QPointF(0, -3.2), 3.9, 1.7);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#3d2218"));
    p.drawEllipse(QPointF(0, -3.1), 2.95, 1.15);
    // Delicate animated steam wisps
    for (int s = 0; s < 2; ++s) {
        double phase = t * 2.6 + s * 2.1;
        double sx = -1.1 + s * 2.2 + std::sin(phase) * 1.1;
        double rise = std::fmod(phase * 1.2, 4.0);
        int a = int(std::clamp((1.0 - rise / 4.0) * 135.0, 0.0, 135.0));
        QPainterPath wisp;
        wisp.moveTo(sx, -5.2 - rise * .5);
        wisp.cubicTo(sx - 1.3, -7.2 - rise * .7, sx + 1.3, -9.2 - rise * .8, sx, -11.0 - rise);
        p.setPen(QPen(QColor(255, 248, 236, a), 1.0, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(wisp);
    }
    p.restore();

    p.restore();
}

/** @brief Draw the studio desktop monitor on a brushed-aluminum stand, drag frame, and status badges. */
void drawBuddyDeskFront(QPainter &p, const Motion &m, double bScale, double t) {
    if (!m.buddyReady)
        return;
    double idle = t - m.typedAt;
    bool typing = m.buddyAtDesk && m.typedAt >= 0 && idle < 2.2;
    const QColor ink("#26211e");

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(m.buddyDesk.x(), m.buddyDesk.y());
    p.scale(bScale, bScale);

    // Freestanding Studio Desktop Monitor on sculpted brushed-aluminum stand, clear of Cat #2
    p.save();
    p.translate(-42, 11);

    // Tight soft shadow under base foot
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 68));
    p.drawEllipse(QPointF(0, 14.8), 13.5, 3.0);

    // Brushed aluminum weighted base plate
    QLinearGradient baseGrad(-11.5, 10.5, 11.5, 15.2);
    baseGrad.setColorAt(0.0, QColor("#eee8de"));
    baseGrad.setColorAt(1.0, QColor("#b2a99c"));
    p.setPen(QPen(ink, .95));
    p.setBrush(baseGrad);
    p.drawRoundedRect(QRectF(-11.5, 10.8, 23.0, 4.4), 1.6, 1.6);

    // Sleek tapered brushed-aluminum curved stand neck
    QPainterPath neck;
    neck.moveTo(-3.4, 11.8);
    neck.quadTo(-2.6, 5.0, -2.0, -1.8);
    neck.lineTo(2.0, -1.8);
    neck.quadTo(2.6, 5.0, 3.4, 11.8);
    neck.closeSubpath();
    QLinearGradient neckGrad(-3.4, 0, 3.4, 0);
    neckGrad.setColorAt(0.0, QColor("#cfc6b9"));
    neckGrad.setColorAt(0.45, QColor("#f2ece3"));
    neckGrad.setColorAt(1.0, QColor("#a99f91"));
    p.setBrush(neckGrad);
    p.drawPath(neck);

    // Warm soft-golden screen-edge light strictly along the inner-right rim facing Cat #2
    int glowA = typing ? 175 : (m.buddyAtDesk ? 115 : 40);
    p.setPen(QPen(QColor(255, 224, 168, glowA), 2.5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(18.8, 2.2), QPointF(17.8, -21.0));

    // Rounded 3D-shaded satin pearl-cream rear monitor shell angled subtly toward Cat #2
    QPainterPath shell;
    shell.moveTo(-16.5, -23.0);
    shell.lineTo(15.2, -21.7);
    shell.quadTo(17.7, -21.6, 17.8, -19.0);
    shell.lineTo(18.6, 0.5);
    shell.quadTo(18.7, 3.0, 16.2, 2.9);
    shell.lineTo(-17.0, 1.5);
    shell.quadTo(-19.5, 1.4, -19.4, -1.2);
    shell.lineTo(-18.7, -20.5);
    shell.quadTo(-18.6, -23.1, -16.5, -23.0);
    shell.closeSubpath();
    QLinearGradient shellGrad(-19.0, -23.0, 18.5, 3.0);
    shellGrad.setColorAt(0.0, QColor("#f3eee5"));
    shellGrad.setColorAt(1.0, QColor("#d5cdc0"));
    p.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(shellGrad);
    p.drawPath(shell);

    // Champagne-metallic top & bottom bevel trim
    p.setPen(QPen(QColor("#b8a07e"), 1.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(-16.2, -21.8), QPointF(15.0, -20.5));
    p.drawLine(QPointF(-16.8, 0.3), QPointF(16.0, 1.7));

    // Subtle thin top rear cooling vent slots
    p.setPen(QPen(QColor(38, 33, 30, 80), .8, Qt::SolidLine, Qt::RoundCap));
    for (int i = -2; i <= 2; ++i) {
        double vx = -0.5 + i * 3.8;
        p.drawLine(QPointF(vx - 1.1, -19.0 + i * .12), QPointF(vx + 1.1, -18.9 + i * .12));
    }

    // Metallic hinge mount plate where the neck meets the monitor back
    p.setPen(QPen(QColor(38, 33, 30, 130), .8));
    p.setBrush(QColor("#bdb4a6"));
    p.drawRoundedRect(QRectF(-5.5, -9.6, 11.0, 8.0), 1.4, 1.4);

    // Delicate warm-gold paw print emblem above the mount
    QColor logoCol = typing ? QColor(234, 162, 62, 240)
                            : (m.buddyAtDesk ? QColor(196, 146, 84, 195) : QColor(156, 142, 126, 120));
    p.setPen(Qt::NoPen);
    p.setBrush(logoCol);
    p.drawEllipse(QPointF(-0.5, -13.0), 2.5, 1.9);
    p.drawEllipse(QPointF(-3.1, -15.8), .95, 1.15);
    p.drawEllipse(QPointF(-1.4, -16.7), .95, 1.15);
    p.drawEllipse(QPointF(0.4, -16.7), .95, 1.15);
    p.drawEllipse(QPointF(2.1, -15.8), .95, 1.15);
    p.restore();

    // Subtle warm-gold dashed drag outline while repositioning the desk
    if (m.draggingDesk) {
        p.setPen(QPen(QColor(251, 191, 36, 200), 1.4, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(-86, -46, 118, 72), 8, 8);
    }
    p.restore();

    // Brief mode banner (triple-click) or resize px badge (Alt+scroll) above Cat #2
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
    if (m.buddyBannerAt >= 0 && t - m.buddyBannerAt < 1.5)
        drawBadge(m.buddyBannerPlay ? "Let's play!" : "Back to work!",
                  m.buddyBannerPlay ? QColor("#10b981") : QColor("#d97706"));
    else if (m.buddyResizeAt >= 0 && t - m.buddyResizeAt < 1.1)
        drawBadge(QString::number(m.buddySizePx) + " px", QColor("#d97706"));
}

/** @brief Draw a cozy warm-shaded comic puff burst for prop pop-in and pop-out vanish. */
static void drawPuffDots(QPainter &p, QPointF center, double progress, double s) {
    if (progress <= 0.0 || progress >= 1.0)
        return;
    double spread = (12.0 + 26.0 * progress) * s;
    double r = (8.5 * (1.0 - progress * .75)) * s;
    int alpha = int(std::clamp((1.0 - progress) * 210.0, 0.0, 210.0));
    p.save();
    p.setPen(QPen(QColor(38, 33, 30, alpha / 3), .7));
    p.setBrush(QColor(255, 250, 240, alpha));
    for (int i = 0; i < 6; ++i) {
        double a = i * 1.0472 + progress * .5;
        p.drawEllipse(center + QPointF(std::cos(a) * spread, -14.0 * s + std::sin(a) * spread * .68), r, r);
    }
    p.restore();
}

/** @brief Draw a stealth stalking prop (bush tree, cupboard, retro TV, cardboard box, aim dot laser, or cactus pot). */
void drawStalkProp(QPainter &p, const StalkProp &prop, double t) {
    if (!prop.active || prop.kind <= 0)
        return;
    const QColor ink("#26211e");
    double age = std::max(0.0, t - prop.bornAt);
    double s = std::clamp(prop.scale, .45, 2.2);

    // Special screen-space tactical laser beam + rotating crosshair reticle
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
        // Dashed red laser line from cat eye line to ball
        QPen laserPen(QColor(239, 68, 68, int(115 + 75 * lock)), 1.5, Qt::DashLine, Qt::RoundCap);
        laserPen.setDashPattern({5.0, 4.0});
        laserPen.setDashOffset(-t * 28.0);
        p.setPen(laserPen);
        p.drawLine(prop.aimFrom, prop.aimTo);
        // Rotating crosshair reticle around target ball that tightens as lock builds
        double reticleR = 23.0 - 7.0 * lock + std::sin(t * 10.0) * 1.4;
        p.translate(prop.aimTo);
        p.rotate(t * (95.0 + 110.0 * lock));
        p.setPen(QPen(QColor(255, 255, 255, 190), 2.8, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(), reticleR, reticleR);
        p.setPen(QPen(QColor(239, 68, 68, 235), 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(), reticleR, reticleR);
        for (int i = 0; i < 4; ++i) {
            p.rotate(90.0);
            p.drawLine(QPointF(reticleR - 4.0, 0), QPointF(reticleR + 6.0, 0));
        }
        // Pulsing glowing red laser dot
        QRadialGradient dotGlow(QPointF(), 8.5);
        dotGlow.setColorAt(0.0, QColor(255, 130, 130, 240));
        dotGlow.setColorAt(0.45, QColor(239, 68, 68, 170));
        dotGlow.setColorAt(1.0, QColor(239, 68, 68, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(dotGlow);
        p.drawEllipse(QPointF(), 8.5, 8.5);
        p.setBrush(QColor("#ffffff"));
        p.drawEllipse(QPointF(), 2.1, 2.1);
        p.restore();
        return;
    }

    // Pop-in elastic bounce and pop-out vanish scale
    double popScale = 1.0;
    if (age < .24) {
        double u = age / .24;
        popScale = u < .7 ? (u / .7) * 1.14 : (1.14 - (u - .7) / .3 * .14);
    }
    if (prop.vanishAt >= 0) {
        double vu = std::clamp((t - prop.vanishAt) / .26, 0.0, 1.0);
        popScale *= std::max(0.0, 1.0 - vu);
        drawPuffDots(p, prop.pos, vu, s);
    } else if (age < .28) {
        drawPuffDots(p, prop.pos, age / .28, s * .82);
    }
    if (popScale <= .04)
        return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(prop.pos);
    double lift = prop.kind == 4 ? (-4.5 * prop.creepLift * s) : 0.0;
    p.translate(0, lift);
    p.rotate(prop.wiggle * 3.8);
    p.scale(s * popScale, s * popScale);

    // Soft tight ground contact shadow beneath prop
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(25, 18, 14, 65));
    if (prop.kind == 2)
        p.drawRoundedRect(QRectF(-28, -2, 56, 10), 4, 4);
    else if (prop.kind == 3)
        p.drawRoundedRect(QRectF(-25, -2, 50, 9), 4, 4);
    else if (prop.kind == 4)
        p.drawRoundedRect(QRectF(-27, -2 - lift / std::max(.1, s * popScale), 54, 10), 3, 3);
    else
        p.drawEllipse(QPointF(0, 2), 20, 6.5);

    switch (prop.kind) {
    case 1: { // Potted leafy bush tree with tiny blossoms
        // Terracotta pot
        QPolygonF pot;
        pot << QPointF(-12, -16) << QPointF(12, -16) << QPointF(9.5, 2) << QPointF(-9.5, 2);
        QLinearGradient potG(-12, -16, 12, 2);
        potG.setColorAt(0.0, QColor("#e07c5f"));
        potG.setColorAt(1.0, QColor("#a54a32"));
        p.setPen(QPen(ink, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(potG);
        p.drawPolygon(pot);
        p.setBrush(QColor("#e88c70"));
        p.drawRoundedRect(QRectF(-13.5, -20.5, 27, 5.2), 1.8, 1.8);
        // Trunk
        p.setBrush(QColor("#784c32"));
        p.drawRoundedRect(QRectF(-3.2, -37, 6.4, 19), 2, 2);
        // Layered lush leafy puffs
        const QPointF puffs[5] = {{-14, -40}, {13, -39}, {-9, -53}, {8, -52}, {0, -45}};
        const double rs[5] = {14.5, 14.0, 14.0, 13.5, 17.0};
        for (int i = 0; i < 5; ++i) {
            QRadialGradient lg(puffs[i] + QPointF(-4, -5), rs[i] * 1.4);
            lg.setColorAt(0.0, QColor("#8bd46f"));
            lg.setColorAt(0.55, QColor("#4d9b4f"));
            lg.setColorAt(1.0, QColor("#2f6838"));
            p.setBrush(lg);
            p.drawEllipse(puffs[i], rs[i], rs[i] * .92);
        }
        // Tiny cream/pink blossom dots
        p.setPen(Qt::NoPen);
        const QPointF buds[4] = {{-10, -45}, {9, -48}, {-2, -58}, {11, -35}};
        for (int i = 0; i < 4; ++i) {
            p.setBrush(i % 2 ? QColor("#fff3df") : QColor("#fda4af"));
            p.drawEllipse(buds[i], 2.5, 2.5);
        }
        break;
    }
    case 2: { // Warm oak/walnut mini cupboard with one ajar door & brass knobs
        p.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        // Bun feet
        p.setBrush(QColor("#5b3822"));
        p.drawEllipse(QPointF(-20, 1), 3.6, 2.8);
        p.drawEllipse(QPointF(20, 1), 3.6, 2.8);
        // Cabinet body
        QLinearGradient cabG(-25, -46, 25, 0);
        cabG.setColorAt(0.0, QColor("#b88052"));
        cabG.setColorAt(1.0, QColor("#7b4d2b"));
        p.setBrush(cabG);
        p.drawRoundedRect(QRectF(-25, -46, 50, 46), 2.5, 2.5);
        // Molded top lip
        p.setBrush(QColor("#cfa072"));
        p.drawRoundedRect(QRectF(-27.5, -50, 55, 5.5), 1.8, 1.8);
        // Left door (closed)
        p.setBrush(QColor("#9c673d"));
        p.drawRoundedRect(QRectF(-21.5, -42, 19.5, 38), 1.5, 1.5);
        p.setPen(QPen(QColor("#694021"), .9));
        p.drawRoundedRect(QRectF(-18.5, -38.5, 13.5, 31), 1.0, 1.0);
        // Right door (slightly ajar showing cozy dark interior)
        p.setPen(QPen(ink, .9));
        p.setBrush(QColor("#362013"));
        p.drawRect(QRectF(2.0, -42, 19.5, 38));
        QPolygonF ajar;
        ajar << QPointF(21.5, -42) << QPointF(29.0, -39.5) << QPointF(29.0, -1.5) << QPointF(21.5, -4.0);
        p.setBrush(QColor("#ab754a"));
        p.drawPolygon(ajar);
        // Tiny brass knobs
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#fbbf24"));
        p.drawEllipse(QPointF(-5.5, -23), 1.8, 1.8);
        p.drawEllipse(QPointF(23.5, -21), 1.6, 1.6);
        // Mini decorative teacup on top
        p.setPen(QPen(ink, .9));
        p.setBrush(QColor("#f5efe4"));
        p.drawRoundedRect(QRectF(-14, -58, 9, 8.2), 2.0, 2.0);
        p.setPen(QPen(QColor("#a84730"), 1.0));
        p.drawLine(QPointF(-13, -55), QPointF(-6, -55));
        break;
    }
    case 3: { // Mid-century mahogany retro CRT TV with rabbit ears
        // Rabbit-ear antennas
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(-4, -44), QPointF(-17, -62));
        p.drawLine(QPointF(4, -44), QPointF(16, -63));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#fbbf24"));
        p.drawEllipse(QPointF(-17, -62), 2.1, 2.1);
        p.drawEllipse(QPointF(16, -63), 2.1, 2.1);
        // Short tapered legs
        p.setPen(QPen(ink, 1.0));
        p.setBrush(QColor("#59321e"));
        p.drawRoundedRect(QRectF(-18, -5, 4.5, 7), 1.2, 1.2);
        p.drawRoundedRect(QRectF(13.5, -5, 4.5, 7), 1.2, 1.2);
        // Mahogany cabinet shell
        QLinearGradient tvG(-24, -44, 24, -4);
        tvG.setColorAt(0.0, QColor("#9a5939"));
        tvG.setColorAt(1.0, QColor("#5c301c"));
        p.setBrush(tvG);
        p.drawRoundedRect(QRectF(-24, -44, 48, 40), 5.0, 5.0);
        // Convex phosphor screen with gentle animated scanlines
        QRadialGradient scrG(-8, -28, 22);
        scrG.setColorAt(0.0, QColor("#dff7eb"));
        scrG.setColorAt(0.55, QColor("#67a39b"));
        scrG.setColorAt(1.0, QColor("#294847"));
        p.setBrush(scrG);
        p.drawRoundedRect(QRectF(-20, -39, 30, 29), 4.5, 4.5);
        p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
        double scanShift = std::fmod(t * 14.0, 4.0);
        for (double sy = -36 + scanShift; sy < -12; sy += 4.0)
            p.drawLine(QPointF(-18, sy), QPointF(8, sy));
        // Speaker grille + rotary dials
        p.setPen(QPen(QColor("#361b0f"), 1.1, Qt::SolidLine, Qt::RoundCap));
        for (double gy = -20; gy <= -12; gy += 2.6)
            p.drawLine(QPointF(13, gy), QPointF(20.5, gy));
        p.setPen(QPen(ink, .8));
        p.setBrush(QColor("#e5d7c1"));
        p.drawEllipse(QPointF(16.8, -34), 3.1, 3.1);
        p.drawEllipse(QPointF(16.8, -26), 3.1, 3.1);
        p.setPen(QPen(ink, 1.0));
        p.drawLine(QPointF(16.8, -34), QPointF(18.6, -35.8));
        p.drawLine(QPointF(16.8, -26), QPointF(14.8, -27.2));
        break;
    }
    case 4: { // Classic stealth kraft cardboard box
        QLinearGradient boxG(-24, -40, 24, 2);
        boxG.setColorAt(0.0, QColor("#d9a971"));
        boxG.setColorAt(1.0, QColor("#a97843"));
        p.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(boxG);
        p.drawRoundedRect(QRectF(-24, -36, 48, 38), 1.8, 1.8);
        // Slightly open top flap
        QPolygonF flap;
        flap << QPointF(-24, -36) << QPointF(-18, -44) << QPointF(18, -44) << QPointF(24, -36);
        p.setBrush(QColor("#e4ba86"));
        p.drawPolygon(flap);
        // Packing tape strip
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(246, 232, 198, 210));
        p.drawRect(QRectF(-4.5, -44, 9, 19));
        // Tiny red "!" + cute paw stamp on box front
        QFont f("Sans Serif");
        f.setBold(true);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(QColor("#c8372d"));
        p.drawText(QRectF(-20, -25, 16, 16), Qt::AlignCenter, "!");
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(78, 49, 25, 165));
        p.drawEllipse(QPointF(8, -14), 3.4, 2.7);
        p.drawEllipse(QPointF(4.6, -18.2), 1.2, 1.4);
        p.drawEllipse(QPointF(7.2, -19.6), 1.2, 1.4);
        p.drawEllipse(QPointF(9.9, -19.2), 1.2, 1.4);
        p.drawEllipse(QPointF(12.1, -17.6), 1.1, 1.3);
        break;
    }
    default: { // Kind 6: Glazed cream planter with lush cactus/succulent pads & pink flower bud
        // Cream ceramic planter
        QLinearGradient pGrad(-13, -18, 13, 2);
        pGrad.setColorAt(0.0, QColor("#f5efe5"));
        pGrad.setColorAt(1.0, QColor("#c8bfb0"));
        p.setPen(QPen(ink, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(pGrad);
        p.drawRoundedRect(QRectF(-13, -18, 26, 20), 4.0, 4.0);
        p.setPen(QPen(QColor("#b89c78"), 1.3));
        p.drawLine(QPointF(-11, -11), QPointF(11, -11));
        // Main cactus paddle + side arms
        p.setPen(QPen(ink, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QLinearGradient cG(-10, -52, 10, -16);
        cG.setColorAt(0.0, QColor("#73c66c"));
        cG.setColorAt(1.0, QColor("#367d40"));
        p.setBrush(cG);
        p.drawRoundedRect(QRectF(-19, -39, 10, 16), 5, 5);
        p.drawRoundedRect(QRectF(9, -43, 10, 17), 5, 5);
        p.drawRoundedRect(QRectF(-9.5, -52, 19, 36), 9.5, 9.5);
        // Subtle vertical ridges
        p.setPen(QPen(QColor(215, 248, 200, 140), 1.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(-3.5, -46), QPointF(-3.5, -21));
        p.drawLine(QPointF(3.5, -46), QPointF(3.5, -21));
        // Tiny pink cactus flower on top
        p.setPen(QPen(ink, .8));
        p.setBrush(QColor("#fb7185"));
        p.drawEllipse(QPointF(-3, -55), 3.6, 3.2);
        p.drawEllipse(QPointF(3, -55), 3.6, 3.2);
        p.setBrush(QColor("#fef08a"));
        p.drawEllipse(QPointF(0, -56.5), 2.8, 2.8);
        break;
    }
    }
    p.restore();
}

/** @brief Draw one articulated curved Koi fish inside the pond's local coordinate frame. */
static void drawKoiFish(QPainter &p, const KoiFish &f, double t) {
    QColor bodyCol("#f8f5ef");
    QColor patch1("#e85038");
    QColor patch2("#2a2625");
    bool hasPatch2 = false;
    if (f.colorKind == 1) {
        bodyCol = QColor("#f5b832");
        patch1 = QColor("#fff3c4");
    } else if (f.colorKind == 2) {
        bodyCol = QColor("#f5efe8");
        patch1 = QColor("#e3523a");
        patch2 = QColor("#292524");
        hasPatch2 = true;
    }
    double wag = std::sin(f.tailPhase);
    p.save();
    p.translate(f.x, f.y);
    p.rotate(f.heading * 57.29578);
    p.scale(f.size, f.size);

    // Subtle soft shadow right beneath fish inside water
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(18, 54, 64, 72));
    p.drawEllipse(QPointF(-2, 3.2), 11.5, 4.0);

    // Flowing forked tail wagging with tailPhase
    QPainterPath tail;
    tail.moveTo(-9, wag * 1.4);
    tail.quadTo(-14, -4.8 + wag * 3.8, -17.5, -5.2 + wag * 4.5);
    tail.quadTo(-14.5, wag * 3.2, -17.5, 5.2 + wag * 4.5);
    tail.quadTo(-14, 4.8 + wag * 3.8, -9, wag * 1.4);
    p.setBrush(QColor(255, 250, 240, 175));
    p.drawPath(tail);

    // Swaying translucent pectoral fins
    double finSway = std::sin(f.tailPhase * .7 + t * .5) * .6;
    p.drawEllipse(QPointF(2.5, -5.2 + finSway), 4.0, 2.2);
    p.drawEllipse(QPointF(2.5, 5.2 - finSway), 4.0, 2.2);

    // Curved 3-segment body outline
    QPainterPath body;
    body.moveTo(10.5, 0);
    body.cubicTo(7.5, -4.8, -2.5, -4.2 + wag * .8, -9.8, wag * 1.6);
    body.cubicTo(-2.5, 4.2 + wag * .8, 7.5, 4.8, 10.5, 0);
    p.setPen(QPen(QColor(35, 45, 50, 95), .65));
    p.setBrush(bodyCol);
    p.drawPath(body);

    // Pattern markings clipped to koi body
    p.save();
    p.setClipPath(body);
    p.setPen(Qt::NoPen);
    p.setBrush(patch1);
    p.drawEllipse(QPointF(3.5, -1.0), 4.2, 3.0);
    p.drawEllipse(QPointF(-4.5, 1.0 + wag * .5), 3.0, 2.4);
    if (hasPatch2) {
        p.setBrush(patch2);
        p.drawEllipse(QPointF(0.2, 1.8), 2.8, 2.1);
        p.drawEllipse(QPointF(-7.2, -0.5 + wag * .8), 2.2, 1.8);
    }
    p.restore();

    // Tiny eyes
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#1e2024"));
    p.drawEllipse(QPointF(7.6, -2.0), .85, .75);
    p.drawEllipse(QPointF(7.6, 2.0), .85, .75);
    p.restore();
}

/** @brief Draw the serene organic koi fish puddle with lily pads, koi, ripples, and splashes. */
void drawKoiPond(QPainter &p, const KoiPond &pond, double t) {
    if (!pond.active)
        return;
    double fadeIn = std::clamp((t - pond.bornAt) / .45, 0.0, 1.0);
    double fadeOut = pond.fadeOutAt >= 0 ? std::clamp(1.0 - (t - pond.fadeOutAt) / .80, 0.0, 1.0) : 1.0;
    double op = fadeIn * fadeOut;
    if (op <= .02)
        return;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(op);
    p.translate(pond.pos);
    p.scale(pond.scale, pond.scale);

    double rx = pond.rx, ry = pond.ry;
    auto buildOrganic = [&](double sx, double sy) {
        QPainterPath path;
        path.moveTo(rx * sx, 0);
        path.cubicTo(rx * sx * .96, ry * sy * .68, rx * sx * .34, ry * sy * 1.06, -rx * sx * .10, ry * sy * .98);
        path.cubicTo(-rx * sx * .62, ry * sy * .96, -rx * sx * 1.06, ry * sy * .48, -rx * sx * .98, -ry * sy * .08);
        path.cubicTo(-rx * sx * .95, -ry * sy * .68, -rx * sx * .35, -ry * sy * 1.04, rx * sx * .18, -ry * sy * .96);
        path.cubicTo(rx * sx * .68, -ry * sy * .92, rx * sx * 1.04, -ry * sy * .50, rx * sx, 0);
        path.closeSubpath();
        return path;
    };

    // Subtle wet outer rim & smooth decorative pebbles
    QPainterPath rim = buildOrganic(1.07, 1.09);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(82, 92, 90, 95));
    p.drawPath(rim);

    // Organic translucent aqua-jade water gradient
    QPainterPath water = buildOrganic(1.0, 1.0);
    QRadialGradient wGrad(QPointF(-12, -10), rx * 1.12);
    wGrad.setColorAt(0.0, QColor(112, 194, 198, 175));
    wGrad.setColorAt(0.58, QColor(68, 152, 162, 190));
    wGrad.setColorAt(1.0, QColor(46, 114, 128, 205));
    p.setPen(QPen(QColor(220, 248, 248, 120), 1.4));
    p.setBrush(wGrad);
    p.drawPath(water);

    // Everything submerged/floating clipped cleanly to puddle contour
    p.save();
    p.setClipPath(water);

    // Soft submerged river pebbles
    const QPointF pebs[5] = {{-48, 20}, {42, -22}, {55, 16}, {-28, -28}, {6, 26}};
    for (int i = 0; i < 5; ++i) {
        p.setPen(Qt::NoPen);
        p.setBrush(i % 2 ? QColor(34, 72, 82, 70) : QColor(140, 170, 168, 55));
        p.drawEllipse(pebs[i], 8.5 + (i % 3) * 2.5, 5.0 + (i % 2) * 1.5);
    }

    // 3 articulated swimming Koi fish
    for (const auto &f : pond.fish)
        drawKoiFish(p, f, t);

    // Subtle sunlit surface shimmer arc
    p.setPen(QPen(QColor(255, 255, 255, 62), 2.2, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(-rx * .65, -ry * .72, rx * .90, ry * .75), 115 * 16, 48 * 16);

    // Concentric expanding ripples
    for (const auto &rp : pond.ripples) {
        double age = t - rp.bornAt;
        if (rp.bornAt < 0 || age < 0 || age > 1.25)
            continue;
        double u = age / 1.25;
        double rad = 3.0 + rp.maxR * u;
        int alpha = int((1.0 - u) * (rp.splash ? 210.0 : 140.0));
        p.setPen(QPen(QColor(240, 253, 255, alpha), rp.splash ? 1.6 : 1.1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(rp.x, rp.y), rad, rad * .62);
        if (u > .22) {
            double r2 = rad * .65;
            p.drawEllipse(QPointF(rp.x, rp.y), r2, r2 * .62);
        }
    }

    // 2 notched green lily pads + 1 tiny pink lotus bud
    auto drawLilyPad = [&](QPointF c, double r, double rotDeg) {
        p.save();
        p.translate(c);
        p.rotate(rotDeg);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 56, 62, 65));
        p.drawPie(QRectF(-r, -r * .78 + 2.5, 2 * r, 2 * r * .78), 18 * 16, 324 * 16);
        QRadialGradient lpG(-r * .3, -r * .25, r * 1.4);
        lpG.setColorAt(0.0, QColor("#7cc96f"));
        lpG.setColorAt(1.0, QColor("#367a44"));
        p.setPen(QPen(QColor("#234f2c"), .8));
        p.setBrush(lpG);
        p.drawPie(QRectF(-r, -r * .78, 2 * r, 2 * r * .78), 18 * 16, 324 * 16);
        p.restore();
    };
    drawLilyPad(QPointF(-46, -15), 14.5, 32.0);
    drawLilyPad(QPointF(48, 12), 12.5, 210.0);
    // Tiny soft-pink lotus bud on the left lily pad
    p.setPen(QPen(QColor("#9f3654"), .65));
    p.setBrush(QColor("#fbcfe8"));
    p.drawEllipse(QPointF(-49, -18), 4.0, 2.8);
    p.drawEllipse(QPointF(-43, -18), 4.0, 2.8);
    p.setBrush(QColor("#f472b6"));
    p.drawEllipse(QPointF(-46, -19.5), 3.2, 3.6);
    p.restore();

    // Sparkling airborne splash droplets on recent splash ripples
    for (const auto &rp : pond.ripples) {
        double age = t - rp.bornAt;
        if (!rp.splash || rp.bornAt < 0 || age < 0 || age > .45)
            continue;
        double u = age / .45;
        int alpha = int((1.0 - u) * 225.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(235, 252, 255, alpha));
        for (int i = 0; i < 4; ++i) {
            double a = i * 1.57 + .55;
            double dx = std::cos(a) * (6.0 + 16.0 * u);
            double dy = std::sin(a) * (3.5 + 8.0 * u) - std::sin(u * 3.14159) * 14.0;
            p.drawEllipse(QPointF(rp.x + dx, rp.y + dy), 2.1 * (1.0 - u * .4), 2.1 * (1.0 - u * .4));
        }
    }
    p.restore();
}
