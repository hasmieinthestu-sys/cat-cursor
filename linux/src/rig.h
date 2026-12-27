#pragma once
#include "draw.h"
/** @brief Per-tick summary returned by the autonomous follower simulation. */
struct CatStep {
    bool active = false;
    bool asleep = false;
    bool batYarn = false;
    int batBallIdx = 0;
    int batStyle = 0; // 1 = gentle dribble, 2 = big launch, 3 = wrestle-kick launch
    bool holdBall = false;
    int holdBallIdx = -1;
    bool ballWrestling = false;
    QPointF holdBallPos{};
    bool stalking = false;
    bool pouncing = false;
    bool roaming = false;
    bool atPond = false;
    bool pondSplash = false;
    bool pettingHead = false;
    bool bellyPlaying = false;
    bool playPurr = false;
    bool playBite = false;
    bool tugCursor = false;
    QPointF tugTarget{};
    QPointF batDir{};
};
/** @brief Per-tick summary returned by the second (glasses/desk) cat simulation. */
struct BuddyStep {
    bool active = false;
    bool batYarn = false;
    int batBallIdx = 0;
    int batStyle = 0;
    QPointF batDir{};
    bool holdBall = false;
    int holdBallIdx = -1;
    bool ballWrestling = false;
    QPointF holdBallPos{};
    bool stalking = false;
    bool pouncing = false;
    bool roaming = false;
    bool atPond = false;
    bool pondSplash = false;
};
/** @brief Advance the cat's world position, steering, reactions, and pose by one frame. */
CatStep stepCat(Motion &m, const QVariantMap &style, double seconds, QSize viewport);
/** @brief Advance the second glasses-wearing desk cat (types at desk, spectates, or joins play). */
BuddyStep stepBuddy(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                    int mainWrestleBallIdx = -1);
/** @brief Reset transient chase state after pause/resume so the cat doesn't jump across frames. */
void resetCatTiming();
/** @brief Project and shade a full articulated animal at the painter's resolution. */
void renderRig(QPainter &p, const QVariantMap &style, const Motion &m, double seconds);
/** @brief Project, shade, and draw round glasses onto the second desk cat. */
void renderBuddy(QPainter &p, const QVariantMap &style, const Motion &m, double seconds);
