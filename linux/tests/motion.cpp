#include "backend.h"
#include "rig.h"
#include <QRectF>
#include <cmath>
#include <gtest/gtest.h>
/** @brief Starting far from the origin must not trigger a reaction. */
TEST(Motion, StartupAndIdle) {
    Motion m;
    m.move({1800, 800}, 1);
    m.move(m.pos, 7);
    EXPECT_EQ(m.last, 1);
    EXPECT_TRUE(m.velocity.isNull());
}
/** @brief Only vigorous repeated reversals produce a fall; gentle strokes trigger purr. */
TEST(Motion, Reversals) {
    Motion m;
    for (int i = 0; i < 10; ++i)
        m.move({30. * i, 0}, i * .02);
    EXPECT_LT(m.dizzy, 0);
    EXPECT_LT(m.happy, 0);
    for (int i = 0; i < 9; ++i)
        m.move({30. * (i % 2), 0}, .2 + i * .02);
    EXPECT_GT(m.dizzy, 0);

    Motion pet;
    for (int i = 0; i < 8; ++i)
        pet.move({25. * (i % 2), 0}, i * .08);
    EXPECT_GT(pet.happy, 0);
    EXPECT_LT(pet.dizzy, 0);
}
/** @brief Thrown yarn must remain reachable at every edge. */
TEST(Motion, Yarn) {
    Motion m;
    m.ball = {20, 20};
    m.speed = {-1000, -1000};
    for (int i = 0; i < 500; ++i) {
        m.bounce({200, 150}, .02);
        EXPECT_TRUE(QRectF(14, 14, 172, 122).contains(m.ball));
    }
    EXPECT_EQ(m.speed.y(), 0);
}
/** @brief Cat chases the pointer naturally instead of teleporting onto it. */
TEST(Motion, ChaseIsSmoothAndStopsBehindPointer) {
    resetCatTiming();
    QVariantMap style{{"size", 43.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", false}};
    Motion m;
    m.move({200, 400}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    ASSERT_TRUE(m.catReady);
    QPointF start = m.catPos;
    m.move({700, 400}, 0.016);
    stepCat(m, style, 0.016, {1920, 1080});
    // First frame must only accelerate partway, never teleport 500 px onto the cursor.
    double firstStep = std::hypot(m.catPos.x() - start.x(), m.catPos.y() - start.y());
    EXPECT_GT(firstStep, 0.0);
    EXPECT_LT(firstStep, 20.0);
    // Let the cat run and settle behind the pointer without overshooting past it.
    double maxX = m.catPos.x();
    for (int i = 2; i <= 120; ++i) {
        stepCat(m, style, i * 0.016, {1920, 1080});
        maxX = std::max(maxX, m.catPos.x());
    }
    double finalGap = std::hypot(m.pos.x() - m.catPos.x(), m.pos.y() - m.catPos.y());
    EXPECT_NEAR(finalGap, 33.0 * 0.64 * (43.0 / 64.0) + 40.0, 10.0);
    EXPECT_LT(maxX, m.pos.x());
    EXPECT_LT(std::hypot(m.catVel.x(), m.catVel.y()), 10.0);
}
/** @brief A quick far flick triggers a tiger-like stalk before pouncing; short moves chase immediately. */
TEST(Motion, QuickFarFlickStalksThenPounces) {
    resetCatTiming();
    QVariantMap style{{"size", 43.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", false}};
    Motion m;
    m.move({200, 400}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    // Medium casual move (~350 px) must NOT trigger stalking.
    m.move({650, 400}, 0.16);
    CatStep shortStep = stepCat(m, style, 0.16, {1920, 1080});
    EXPECT_FALSE(shortStep.stalking);
    // Let it settle, then flick sharply far across the screen (> 480 px).
    for (int i = 1; i <= 50; ++i)
        stepCat(m, style, 0.16 + i * 0.016, {1920, 1080});
    double tFlick = 0.16 + 51 * 0.016;
    m.move({1350, 400}, tFlick);
    CatStep s0 = stepCat(m, style, tFlick, {1920, 1080});
    EXPECT_TRUE(s0.stalking);
    bool sawPounce = false;
    double maxSpeed = 0.0;
    for (int i = 1; i <= 120; ++i) {
        CatStep s = stepCat(m, style, tFlick + i * 0.016, {1920, 1080});
        if (i == 12) {
            EXPECT_TRUE(s.stalking);
            EXPECT_LT(std::hypot(m.catVel.x(), m.catVel.y()), 120.0);
        }
        if (s.pouncing)
            sawPounce = true;
        maxSpeed = std::max(maxSpeed, std::hypot(m.catVel.x(), m.catVel.y()));
    }
    EXPECT_TRUE(sawPounce);
    EXPECT_GT(maxSpeed, 600.0);
    EXPECT_LT(std::hypot(m.catVel.x(), m.catVel.y()), 12.0);
}
/** @brief Flicking quickly twice in a row triggers stalking both times. */
TEST(Motion, TwoQuickFlicksBothStalk) {
    resetCatTiming();
    QVariantMap style{{"size", 43.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", false}};
    Motion m;
    m.move({200, 400}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    double t = 0.016;
    m.move({1150, 400}, t);
    EXPECT_TRUE(stepCat(m, style, t, {1920, 1080}).stalking);
    // Advance until right after the first pounce completes, then immediately flick back left.
    bool pounced = false;
    for (int i = 0; i < 60; ++i) {
        t += 0.016;
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.pouncing)
            pounced = true;
        else if (pounced && !s.stalking)
            break;
    }
    EXPECT_TRUE(pounced);
    t += 0.16;
    m.move({200, 400}, t);
    EXPECT_TRUE(stepCat(m, style, t, {1920, 1080}).stalking);
}
/** @brief Gentle head petting makes it happy; gentle torso rubbing starts belly-play and fast flick ends it. */
TEST(Motion, HeadPetAndBellyPlaySession) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", false}};
    Motion m;
    m.move({500, 500}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    // Settle the cat near the cursor first.
    double t = 0.0;
    for (int i = 1; i <= 80; ++i) {
        t = i * 0.016;
        stepCat(m, style, t, {1920, 1080});
    }
    // Gently stroke around the cat's head (slightly above its feet).
    m.hasHandSpeed = true;
    m.handSpeed = 120.0;
    QPointF headPos(m.catPos.x() - 10, m.catPos.y() - 32);
    m.move(headPos, t + 0.016);
    CatStep pet = stepCat(m, style, t + 0.016, {1920, 1080});
    EXPECT_TRUE(pet.pettingHead);
    // Move smoothly down onto the torso and rub gently until belly-play triggers.
    bool enteredBelly = false, sawTug = false, lockedNearPocket = false;
    for (int i = 2; i <= 50; ++i) {
        double nt = t + i * 0.016;
        QPointF torsoPos(m.catPos.x() + 2, m.catPos.y() - 14);
        m.handSpeed = 120.0;
        m.handDelta = QPointF(0, 0);
        m.move(torsoPos, nt);
        CatStep s = stepCat(m, style, nt, {1920, 1080});
        if (s.bellyPlaying) {
            enteredBelly = true;
            // Small slow hand nudge stays tightly locked near the hug pocket.
            m.handDelta = QPointF(8, 0);
            m.move(torsoPos + QPointF(30, 0), nt + 0.001);
            CatStep tstep = stepCat(m, style, nt + 0.016, {1920, 1080});
            if (tstep.tugCursor) {
                sawTug = true;
                lockedNearPocket = std::hypot(tstep.tugTarget.x() - torsoPos.x(),
                                              tstep.tugTarget.y() - torsoPos.y()) <= 10.0;
            }
            // Fast hand movement ends belly-play immediately.
            m.handSpeed = 1200.0;
            m.handDelta = QPointF(20, 0);
            CatStep escaped = stepCat(m, style, nt + 0.032, {1920, 1080});
            EXPECT_FALSE(escaped.bellyPlaying);
            EXPECT_FALSE(escaped.tugCursor);
            break;
        }
    }
    EXPECT_TRUE(enteredBelly);
    EXPECT_TRUE(sawTug);
    EXPECT_TRUE(lockedNearPocket);

    // Sustained slow pull also escapes cleanly once accumulated pull reaches threshold.
    double nt = t + 2.5;
    m.handSpeed = 150.0;
    m.handDelta = QPointF(0, 0);
    bool reentered = false, pulledFree = false;
    for (int i = 0; i < 60; ++i) {
        nt += 0.016;
        QPointF torsoPos(m.catPos.x() + 2, m.catPos.y() - 14);
        m.move(torsoPos, nt);
        CatStep s = stepCat(m, style, nt, {1920, 1080});
        if (s.bellyPlaying) {
            reentered = true;
            break;
        }
    }
    ASSERT_TRUE(reentered);
    for (int i = 0; i < 20; ++i) {
        nt += 0.016;
        m.handSpeed = 200.0;
        m.handDelta = QPointF(14, 0);
        CatStep s = stepCat(m, style, nt, {1920, 1080});
        if (!s.bellyPlaying && !s.tugCursor) {
            pulledFree = true;
            break;
        }
    }
    EXPECT_TRUE(pulledFree);
}
/** @brief Back-and-forth strokes during head petting or belly-play never trigger spin reversals. */
TEST(Motion, PettingNeverTriggersSpinReversals) {
    Motion m;
    m.move({500, 500}, 0.0);
    m.pettingHead = true;
    for (int i = 1; i <= 12; ++i)
        m.move({500. + 25. * (i % 2), 500}, i * 0.04);
    EXPECT_LT(m.happy, 0);
    EXPECT_LT(m.dizzy, 0);

    m.pettingHead = false;
    m.bellyPlaying = true;
    for (int i = 13; i <= 24; ++i)
        m.move({500. + 30. * (i % 2), 500}, i * 0.02);
    EXPECT_LT(m.happy, 0);
    EXPECT_LT(m.dizzy, 0);
}
/** @brief 3D ball arcs vertically, bounces back to the floor, rolls with spin, and stays in bounds. */
TEST(Motion, Ball3DBounceAndRoll) {
    Motion m;
    m.ball = {400, 300};
    m.ballZ = 0;
    m.ballVz = 420;
    m.speed = {220, 0};
    double peakZ = 0;
    for (int i = 0; i < 300; ++i) {
        m.bounce({1000, 800}, 0.016);
        peakZ = std::max(peakZ, m.ballZ);
        EXPECT_TRUE(QRectF(14, 14, 972, 772).contains(m.ball));
    }
    EXPECT_GT(peakZ, 40.0);
    EXPECT_EQ(m.ballZ, 0.0);
    EXPECT_GT(m.ballRollX, 1.0);
    EXPECT_LT(std::abs(m.ball.y() - 300.0), 1.0);
    EXPECT_TRUE(m.speed.isNull());
}
/** @brief In free roam with yarn, the cat performs a long stalk (5-9.5s) from afar before rushing the ball. */
TEST(Motion, FreeRoamPlaysAndStalksBall) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m;
    m.ball = {1100, 400};
    m.move({200, 400}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawStalk = false, sawPounce = false, sawInteract = false;
    int stalkTicks = 0;
    double startCatX = m.catPos.x();
    for (int i = 1; i <= 800; ++i) {
        double t = i * 0.016;
        // Keep mouse parked far left while ball sits far right.
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.stalking) {
            sawStalk = true;
            stalkTicks++;
        }
        if (s.pouncing)
            sawPounce = true;
        if (s.batYarn || s.ballWrestling) {
            sawInteract = true;
            break;
        }
    }
    EXPECT_TRUE(sawStalk);
    EXPECT_GE(stalkTicks * 0.016, 4.5);
    EXPECT_TRUE(sawPounce);
    EXPECT_TRUE(sawInteract);
    EXPECT_GT(m.catPos.x(), startCatX + 300.0);
}
/** @brief Desk cat stays at its desk in work mode, leaves to stalk/play on buddyPlay, and returns when toggled back. */
TEST(Motion, BuddyDeskSpectateAndJoinPlay) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true},
                      {"buddy", true}, {"buddyPlay", false}};
    Motion m;
    m.ball = {900, 450};
    m.move({300, 450}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    stepBuddy(m, style, 0.0, {1920, 1080}, -1);
    ASSERT_TRUE(m.buddyReady);
    EXPECT_TRUE(m.buddyAtDesk);
    double t = 0.0;
    for (int i = 1; i <= 30; ++i) {
        t = i * 0.016;
        stepBuddy(m, style, t, {1920, 1080}, -1);
    }
    EXPECT_TRUE(m.buddyAtDesk);

    // Switch buddyPlay on -> leaves desk, stalks from afar, rushes, and plays with the ball.
    style["buddyPlay"] = true;
    bool leftDesk = false, sawStalk = false, interacted = false;
    for (int i = 1; i <= 800; ++i) {
        t += 0.016;
        BuddyStep b = stepBuddy(m, style, t, {1920, 1080}, -1);
        if (!m.buddyAtDesk)
            leftDesk = true;
        if (b.stalking)
            sawStalk = true;
        if (b.batYarn || b.ballWrestling) {
            interacted = true;
            break;
        }
    }
    EXPECT_TRUE(leftDesk);
    EXPECT_TRUE(sawStalk);
    EXPECT_TRUE(interacted);

    // Switch buddyPlay off -> heads back toward desk.
    double distBefore = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
    style["buddyPlay"] = false;
    for (int i = 1; i <= 60; ++i) {
        t += 0.016;
        stepBuddy(m, style, t, {1920, 1080}, -1);
    }
    double distAfter = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
    EXPECT_LT(distAfter, distBefore);
}
/** @brief Both 3D balls bounce inside bounds and exchange momentum elastically on collision. */
TEST(Motion, SecondBallPhysicsAndCollision) {
    Motion m;
    m.ball = {400, 300};
    m.speed = {300, 0};
    m.ballZ = 0;
    m.ballVz = 220;
    m.ball2.pos = {460, 300};
    m.ball2.speed = {-300, 0};
    m.ball2.z = 0;
    m.ball2.vz = 220;
    m.ball2Ready = true;
    bool bouncedApart = false;
    for (int i = 0; i < 60; ++i) {
        m.bounceBalls({1000, 800}, 0.016);
        EXPECT_TRUE(QRectF(14, 14, 972, 772).contains(m.ball));
        EXPECT_TRUE(QRectF(14, 14, 972, 772).contains(m.ball2.pos));
        if (m.speed.x() < 0 && m.ball2.speed.x() > 0)
            bouncedApart = true;
    }
    EXPECT_TRUE(bouncedApart);
    EXPECT_GT(m.ball2.pos.x(), m.ball.x());
}
/** @brief With 2 balls, the cat takes a free-roam break after a play burst instead of endlessly chasing. */
TEST(Motion, FreeRoamBreaksAfterBurstAndStalksLong) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m;
    m.ball = {1150, 400};
    m.ball2.pos = {1350, 620};
    m.ball2.style = 1;
    m.ball2Ready = true;
    m.move({200, 400}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawRoam = false, sawLongStalk = false;
    int curStalkTicks = 0, maxStalkTicks = 0;
    for (int i = 1; i <= 2400; ++i) {
        double t = i * 0.016;
        m.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.batYarn) {
            m.ballVelRef(s.batBallIdx) = s.batDir * (s.batStyle == 1 ? 210.0 : 520.0);
            m.ballVertVelRef(s.batBallIdx) = s.batStyle == 1 ? 50.0 : 260.0;
        }
        if (s.stalking) {
            curStalkTicks++;
            maxStalkTicks = std::max(maxStalkTicks, curStalkTicks);
        } else {
            curStalkTicks = 0;
        }
        if (s.roaming)
            sawRoam = true;
        if (maxStalkTicks * 0.016 >= 4.5)
            sawLongStalk = true;
        if (sawRoam && sawLongStalk)
            break;
    }
    EXPECT_TRUE(sawLongStalk);
    EXPECT_TRUE(sawRoam);
}
/** @brief Desk cat moves cleanly with buddyX/buddyY and draggingDesk, and clamps large buddySize inside bounds. */
TEST(Motion, BuddyDeskMoveAndResize) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true},
                      {"buddy", true}, {"buddyPlay", false}, {"buddySize", 56.0},
                      {"buddyX", 50.0}, {"buddyY", 50.0}};
    Motion m;
    m.move({200, 200}, 0.0);
    stepBuddy(m, style, 0.0, {1920, 1080}, -1);
    ASSERT_TRUE(m.buddyReady);
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_NEAR(m.buddyDesk.x(), 960.0, 1.0);
    EXPECT_NEAR(m.buddyDesk.y(), 540.0, 1.0);

    // Slider relocation carries seated Cat #2 along seamlessly.
    style["buddyX"] = 25.0;
    style["buddyY"] = 30.0;
    stepBuddy(m, style, 0.016, {1920, 1080}, -1);
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_NEAR(m.buddyDesk.x(), 480.0, 1.0);
    EXPECT_NEAR(m.buddyDesk.y(), 324.0, 1.0);
    EXPECT_EQ(m.buddyPos, m.buddyDesk);

    // Extreme corner positions with maximum size clamp safely inside the viewport.
    style["buddySize"] = 140.0;
    double bk = 140.0 / 64.0;
    style["buddyX"] = 0.0;
    style["buddyY"] = 0.0;
    stepBuddy(m, style, 0.032, {1920, 1080}, -1);
    EXPECT_GE(m.buddyDesk.x(), 90.0 * bk - 0.5);
    EXPECT_GE(m.buddyDesk.y(), 56.0 * bk - 0.5);
    style["buddyX"] = 100.0;
    style["buddyY"] = 100.0;
    stepBuddy(m, style, 0.048, {1920, 1080}, -1);
    EXPECT_LE(m.buddyDesk.x(), 1920.0 - 38.0 * bk + 0.5);
    EXPECT_LE(m.buddyDesk.y(), 1080.0 - 34.0 * bk + 0.5);

    // Direct dragging overrides slider position and keeps Cat #2 seated on the desk.
    m.draggingDesk = true;
    m.buddyDesk = {720.0, 610.0};
    stepBuddy(m, style, 0.064, {1920, 1080}, -1);
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_NEAR(m.buddyDesk.x(), 720.0, 1.0);
    EXPECT_NEAR(m.buddyDesk.y(), 610.0, 1.0);
    EXPECT_EQ(m.buddyPos, m.buddyDesk);
}
/** @brief Stalking a far ball spawns a random stealth prop that vanishes once the cat catches the ball. */
TEST(Motion, StalkPropSpawnsAndVanishesOnBallCatch) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m;
    m.ball = {1150, 420};
    m.move({200, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawProp = false, sawVanishStart = false, propGoneAfterCatch = false;
    for (int i = 1; i <= 900; ++i) {
        double t = i * 0.016;
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.stalking && m.stalkProp[0].active) {
            sawProp = true;
            EXPECT_GE(m.stalkProp[0].kind, 1);
            EXPECT_LE(m.stalkProp[0].kind, 6);
        }
        if (m.stalkProp[0].active && m.stalkProp[0].vanishAt >= 0)
            sawVanishStart = true;
        if (sawVanishStart && !m.stalkProp[0].active) {
            propGoneAfterCatch = true;
            break;
        }
    }
    EXPECT_TRUE(sawProp);
    EXPECT_TRUE(sawVanishStart);
    EXPECT_TRUE(propGoneAfterCatch);
}
/** @brief Koi pond keeps fish in bounds, splashes startle them, cats visit & splash, and idle pond fades out. */
TEST(Motion, KoiPondSpawnsAndCatSplashesFish) {
    resetCatTiming();
    Motion m;
    m.pond.spawn({760, 520}, 0.0, 1.0);
    ASSERT_TRUE(m.pond.active);
    double rx = m.pond.rx * .74 + 0.5;
    double ry = m.pond.ry * .74 + 0.5;
    for (int i = 1; i <= 60; ++i) {
        m.pond.step(i * 0.016, 0.016, {100, 100}, 0.0);
        for (const auto &f : m.pond.fish) {
            double norm = (f.x * f.x) / (rx * rx) + (f.y * f.y) / (ry * ry);
            EXPECT_LE(norm, 1.05);
        }
    }
    // Splash near fish #0 startles it.
    double fx = m.pond.fish[0].x, fy = m.pond.fish[0].y;
    m.pond.addRipple(fx, fy, 1.0, 36.0, true);
    EXPECT_GT(m.pond.fish[0].dartTimer, 0.0);

    // Idle pond without visitors fades out after 4.0s + 0.85s.
    double t = 1.0;
    for (int i = 0; i < 400; ++i) {
        t += 0.016;
        m.pond.step(t, 0.016, {100, 100}, 0.0);
        if (!m.pond.active)
            break;
    }
    EXPECT_FALSE(m.pond.active);

    // In free roam with yarn, cat eventually chooses the pond and splashes fish (or verify direct visit).
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m2;
    m2.ball = {1200, 420};
    m2.ball2.pos = {1360, 620};
    m2.ball2.style = 1;
    m2.ball2Ready = true;
    m2.move({200, 420}, 0.0);
    stepCat(m2, style, 0.0, {1920, 1080});
    bool sawPond = false, sawSplash = false;
    for (int i = 1; i <= 25000; ++i) {
        double nt = i * 0.016;
        m2.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m2, style, nt, {1920, 1080});
        if (s.batYarn) {
            m2.ballVelRef(s.batBallIdx) = s.batDir * (s.batStyle == 1 ? 210.0 : 520.0);
            m2.ballVertVelRef(s.batBallIdx) = s.batStyle == 1 ? 50.0 : 260.0;
        }
        if (s.atPond)
            sawPond = true;
        if (s.pondSplash) {
            sawSplash = true;
            break;
        }
    }
    EXPECT_TRUE(sawPond);
    EXPECT_TRUE(sawSplash);
}
