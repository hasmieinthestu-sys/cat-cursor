#pragma once
#include "backend.h"
#include <QPainter>
/** @brief Draw one pose in a local coordinate system centered on the cat. */
void drawPet(QPainter &p, const QVariantMap &s, const Motion &m, double t);
/** @brief Draw the companion cat and its transient mode/reaction badges. */
void drawCompanion(QPainter &p, const QVariantMap &s, const Motion &m, double t);
/** @brief Draw one 3D floor-space toy ball (style 0 = pink yarn ball, 1 = green tennis ball). */
void drawToyBall(QPainter &p, QPointF pos, QPointF speed, double z, double rollX, double rollY, int style);
/** @brief Draw the 3D-space yarn ball with height-scaled shadow, radial shading, and rolling wraps. */
void drawYarnBall(QPainter &p, const Motion &m);
/** @brief Draw a stealth stalking prop (cardboard box or aim dot laser reticle). */
void drawStalkProp(QPainter &p, const StalkProp &prop, double t);
/** @brief Draw a pushable top-shelf prop (mug, plant, cactus, popcorn, jingle ball, or mini bush). */
void drawShelfProp(QPainter &p, const ShelfProp &prop, double t);
/** @brief Draw the 2D cel-shaded stone-rimmed koi pond underneath dipping cats and balls. */
void drawKoiPond(QPainter &p, const KoiPond &pond, double t);
/** @brief Draw foreground 2D water ripples, airborne splash droplets, resize badge, and drag outline on top of dipping paws. */
void drawKoiPondSplashes(QPainter &p, const KoiPond &pond, double t, bool dragging, int resizePct = 0);
/** @brief Draw the boutique studio PC tower, mechanical keyboard, mouse, and mug beneath Cat #2. */
void drawBuddyDeskBack(QPainter &p, const Motion &m, double bScale, double t);
/** @brief Draw the studio desktop monitor on a brushed-aluminum stand, drag outline, and badges. */
void drawBuddyDeskFront(QPainter &p, const Motion &m, double bScale, double t);
/** @brief Draw a cozy 2D cel-shaded striped popcorn bucket beside the movie-watching cats. */
void drawMoviePopcorn(QPainter &p, QPointF pos, double scale, double t, double opacity = 1.0);
/** @brief Draw subtle soft-paw comic swat spark lines during cat-to-cat play fighting. */
void drawPlayFightFX(QPainter &p, const Motion &m, double t);
/** @brief Draw a crisp white-outlined floating status/resize badge centered at a point. */
void drawFloatingBadge(QPainter &p, QPointF center, const QString &text, QColor color, int pixelSize = 11);
