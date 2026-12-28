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
    bool bounding = false;
    bool pouncing = false;
    bool roaming = false;
    bool atPond = false;
    bool pondSplash = false;
    bool subtleReact = false;
    bool watchingMovie = false;
    bool pondClimbing = false;
    bool pondPerched = false;
    bool pettingHead = false;
    bool bellyPlaying = false;
    bool playFighting = false;
    bool playFightSwat = false;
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
    bool bounding = false;
    bool pouncing = false;
    bool roaming = false;
    bool atPond = false;
    bool pondSplash = false;
    bool subtleReact = false;
    bool watchingMovie = false;
    bool pondClimbing = false;
    bool pondPerched = false;
    bool asleep = false;
    bool followingMouse = false;
};
/** @brief Per-tick summary returned by the top-shelf mischief cats simulation. */
struct ShelfStep {
    bool active = false;
    bool propNudged = false;
    bool propShoved = false;
    bool propBounced = false;
};
/** @brief Per-tick summary returned by manually added floor cats. */
struct ExtraFloorStep {
    bool active = false;
    bool batYarn = false;
    int batBallIdx = 0;
    int batStyle = 1;
    QPointF batDir{};
};
/** @brief Advance the cat's world position, steering, reactions, and pose by one frame. */
CatStep stepCat(Motion &m, const QVariantMap &style, double seconds, QSize viewport);
/** @brief Advance the companion (calico/marmalade) cat that follows the mouse or free-roams. */
BuddyStep stepCompanion(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                        int mainWrestleBallIdx = -1, int buddyWrestleBallIdx = -1);
/** @brief Advance the glasses-wearing desk cat (types at desk, follows mouse, or joins play). */
BuddyStep stepBuddy(Motion &m, const QVariantMap &style, double seconds, QSize viewport,
                    int mainWrestleBallIdx = -1, int compWrestleBallIdx = -1);
/** @brief Advance the top-shelf cats and pushable/falling shelf props. */
ShelfStep stepShelf(Motion &m, const QVariantMap &style, double seconds, QSize viewport);
/** @brief Advance manually added floor cats (follow mouse or free-roam). */
ExtraFloorStep stepExtraFloorCats(Motion &m, const QVariantMap &style, double seconds, QSize viewport);
/** @brief Reset transient chase state after pause/resume so the cat doesn't jump across frames. */
void resetCatTiming();
/** @brief Project and shade a full articulated animal at the painter's resolution. */
void renderRig(QPainter &p, const QVariantMap &style, const Motion &m, double seconds);
/** @brief Project and shade the companion cat. */
void renderCompanion(QPainter &p, const QVariantMap &style, const Motion &m, double seconds);
/** @brief Project, shade, and draw round glasses onto the second desk cat. */
void renderBuddy(QPainter &p, const QVariantMap &style, const Motion &m, double seconds);
/** @brief Project and shade one top-shelf cat by index (optionally overriding coat preset). */
void renderShelfCat(QPainter &p, const QVariantMap &style, const Motion &m, int idx, double seconds,
                    const QVariantMap &presetOverride = {});
/** @brief Project and shade one manually added floor cat by index (with transient mode/resize badge). */
void renderExtraFloorCat(QPainter &p, const QVariantMap &catStyle, const Motion &m, int idx, double seconds);
