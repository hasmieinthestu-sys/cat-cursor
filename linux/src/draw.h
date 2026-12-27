#pragma once
#include "backend.h"
#include <QPainter>
/** @brief Draw one pose in a local coordinate system centered on the cat. */
void drawPet(QPainter &p, const QVariantMap &s, const Motion &m, double t);
/** @brief Draw one 3D floor-space toy ball (style 0 = pink yarn ball, 1 = green tennis ball). */
void drawToyBall(QPainter &p, QPointF pos, QPointF speed, double z, double rollX, double rollY, int style);
/** @brief Draw the 3D-space yarn ball with height-scaled shadow, radial shading, and rolling wraps. */
void drawYarnBall(QPainter &p, const Motion &m);
/** @brief Draw a stealth stalking prop (tree, cupboard, retro TV, box, aim dot laser, or cactus pot). */
void drawStalkProp(QPainter &p, const StalkProp &prop, double t);
/** @brief Draw the serene koi fish puddle with lily pads, animated koi, ripples, and splashes. */
void drawKoiPond(QPainter &p, const KoiPond &pond, double t);
/** @brief Draw the boutique studio PC tower, mechanical keyboard, mouse, and mug beneath Cat #2. */
void drawBuddyDeskBack(QPainter &p, const Motion &m, double bScale, double t);
/** @brief Draw the studio desktop monitor on a brushed-aluminum stand, drag outline, and badges. */
void drawBuddyDeskFront(QPainter &p, const Motion &m, double bScale, double t);
