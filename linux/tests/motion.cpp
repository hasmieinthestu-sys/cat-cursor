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

    // Switch buddyPlay off (with active typing) -> heads back toward desk.
    double distBefore = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
    style["buddyPlay"] = false;
    m.typedAt = t;
    for (int i = 1; i <= 60; ++i) {
        t += 0.016;
        m.typedAt = t;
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
/** @brief Stalking without nearby cover spawns only Cardboard Box (4) or Laser Reticle (5) — never random furniture — and vanishes cleanly. */
TEST(Motion, StalkPropSpawnsAndVanishesOnBallCatch) {
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true},
                      {"pondEnabled", false}, {"buddy", false}};
    bool sawProp = false, sawVanishStart = false, propGoneAfterCatch = false;
    for (int trial = 0; trial < 8 && !propGoneAfterCatch; ++trial) {
        resetCatTiming();
        Motion m;
        m.ball = {1150, 420};
        m.move({500, 420}, 0.0);
        stepCat(m, style, 0.0, {1920, 1080});
        bool trialVanish = false;
        for (int i = 1; i <= 900; ++i) {
            double t = i * 0.016;
            CatStep s = stepCat(m, style, t, {1920, 1080});
            if (m.stalkProp[0].active) {
                sawProp = true;
                EXPECT_TRUE(m.stalkProp[0].kind == 4 || m.stalkProp[0].kind == 5)
                    << "Unexpected stalkProp kind: " << m.stalkProp[0].kind;
            }
            if (s.stalking && m.stalkProp[0].active) {
                EXPECT_TRUE(m.stalkProp[0].kind == 4 || m.stalkProp[0].kind == 5);
            }
            if (m.stalkProp[0].active && m.stalkProp[0].vanishAt >= 0) {
                sawVanishStart = true;
                trialVanish = true;
            }
            if (trialVanish && !m.stalkProp[0].active) {
                propGoneAfterCatch = true;
                break;
            }
        }
    }
    EXPECT_TRUE(sawProp);
    EXPECT_TRUE(sawVanishStart);
    EXPECT_TRUE(propGoneAfterCatch);
}
/** @brief When a real koi pond sits nearby, stalking never spawns random furniture (kinds 1, 2, 3, or 6) and still completes stalks/catches. */
TEST(Motion, RealCoverStalkingNeverSpawnsRandomFurniture) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true},
                      {"pondEnabled", true}, {"pondCount", 1}, {"buddy", false}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({520, 420}, 0.0, 1.0);
    m.ball = {1250, 420};
    m.move({380, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawStalk = false, sawBoundOrPounce = false;
    for (int i = 1; i <= 1200; ++i) {
        double t = i * 0.016;
        m.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.stalking)
            sawStalk = true;
        if (s.bounding || s.pouncing)
            sawBoundOrPounce = true;
        if (m.stalkProp[0].active) {
            EXPECT_NE(m.stalkProp[0].kind, 1);
            EXPECT_NE(m.stalkProp[0].kind, 2);
            EXPECT_NE(m.stalkProp[0].kind, 3);
            EXPECT_NE(m.stalkProp[0].kind, 6);
            EXPECT_TRUE(m.stalkProp[0].kind == 4 || m.stalkProp[0].kind == 5);
        }
        if (s.batYarn) {
            m.ballVelRef(s.batBallIdx) = s.batDir * 240.0;
            m.ballVertVelRef(s.batBallIdx) = 60.0;
        }
        if (sawStalk && sawBoundOrPounce && i > 700)
            break;
    }
    EXPECT_TRUE(sawStalk);
    EXPECT_TRUE(sawBoundOrPounce);
}
/** @brief Persistent koi pond stays on screen, splashes startle fish, cats visit ~30s with paw dips, and drag carries them. */
TEST(Motion, KoiPondSpawnsAndCatSplashesFish) {
    resetCatTiming();
    Motion m;
    m.pond.persistent = true;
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

    // Persistent pond stays active even after > 6s idle without moving randomly, and emits ambient spout ripples.
    QPointF origPos = m.pond.pos;
    double t = 1.0;
    double latestAmbient = m.pond.ripples[0].bornAt;
    for (int i = 0; i < 450; ++i) {
        t += 0.016;
        m.pond.step(t, 0.016, {100, 100}, 0.0);
    }
    for (const auto &rp : m.pond.ripples)
        latestAmbient = std::max(latestAmbient, rp.bornAt);
    EXPECT_TRUE(m.pond.active);
    EXPECT_EQ(m.pond.pos, origPos);
    EXPECT_GT(latestAmbient, t - 1.2);

    // Non-persistent pond still fades out after 4.0s + 0.85s.
    m.pond.persistent = false;
    for (int i = 0; i < 400; ++i) {
        t += 0.016;
        m.pond.step(t, 0.016, {100, 100}, 0.0);
        if (!m.pond.active)
            break;
    }
    EXPECT_FALSE(m.pond.active);

    // In free roam with a persistent pond, cat plays ball ~30s, visits pond ~30s with multiple paw dips,
    // stays carried when the pond is dragged, and returns to ball play afterward.
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m2;
    m2.pond.persistent = true;
    m2.pond.spawn({460, 640}, 0.0, 1.0);
    m2.ball = {1200, 420};
    m2.ball2.pos = {1360, 620};
    m2.ball2.style = 1;
    m2.ball2Ready = true;
    m2.move({200, 420}, 0.0);
    stepCat(m2, style, 0.0, {1920, 1080});
    bool sawPond = false, leftPondAfterSession = false, testedDrag = false;
    int pondTicks = 0, splashCount = 0;
    for (int i = 1; i <= 7000; ++i) {
        double nt = i * 0.016;
        m2.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m2, style, nt, {1920, 1080});
        if (s.batYarn) {
            m2.ballVelRef(s.batBallIdx) = s.batDir * (s.batStyle == 1 ? 210.0 : 520.0);
            m2.ballVertVelRef(s.batBallIdx) = s.batStyle == 1 ? 50.0 : 260.0;
        }
        if (s.atPond) {
            sawPond = true;
            pondTicks++;
        } else if (sawPond) {
            leftPondAfterSession = true;
            break;
        }
        if (s.pondSplash) {
            splashCount++;
            if (!testedDrag) {
                QPointF before = m2.catPos;
                m2.draggingPond = true;
                m2.pond.pos += QPointF(80.0, -40.0);
                stepCat(m2, style, nt + 0.008, {1920, 1080});
                EXPECT_NEAR(m2.catPos.x() - before.x(), 80.0, 8.0);
                EXPECT_NEAR(m2.catPos.y() - before.y(), -40.0, 8.0);
                m2.draggingPond = false;
                testedDrag = true;
            }
        }
    }
    EXPECT_TRUE(sawPond);
    EXPECT_GE(pondTicks * 0.016, 20.0);
    EXPECT_GE(splashCount, 2);
    EXPECT_TRUE(testedDrag);
    EXPECT_TRUE(leftPondAfterSession);
}
/** @brief Scrolling and close mouse hovers in free roam never disrupt stalking; only subtle micro-reactions fire. */
TEST(Motion, FreeRoamScrollAndHoverDoNotDisrupt) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m;
    m.ball = {1150, 400};
    m.move({200, 400}, 0.0);
    CatStep s0 = stepCat(m, style, 0.0, {1920, 1080});
    ASSERT_TRUE(s0.stalking);
    bool propWasActive = m.stalkProp[0].active;
    if (propWasActive) {
        EXPECT_TRUE(m.stalkProp[0].kind == 4 || m.stalkProp[0].kind == 5);
    }

    // Mid-stalk: trigger a scroll and hover the mouse gently right over the cat.
    double t = 0.32;
    for (int i = 1; i <= 20; ++i)
        stepCat(m, style, i * 0.016, {1920, 1080});
    m.roll = t;
    m.hasHandSpeed = true;
    m.handSpeed = 120.0;
    m.move(m.catPos + QPointF(0, -18.0), t + 0.016);
    CatStep s = stepCat(m, style, t + 0.016, {1920, 1080});
    EXPECT_TRUE(s.stalking);
    EXPECT_EQ(m.stalkProp[0].active, propWasActive);
    EXPECT_FALSE(s.pettingHead);
    EXPECT_FALSE(s.bellyPlaying);
    EXPECT_FALSE(s.tugCursor);
    EXPECT_TRUE(s.subtleReact);
}
/** @brief Fullscreen / manual movie mode moves all cats to the bottom-left corner without clutter or disruptions. */
TEST(Motion, MovieAndFullscreenModeMovesCatsToBottomLeft) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0},      {"distance", 40.0}, {"idle", 20.0},   {"yarn", true},
                      {"freeRoam", true},  {"movieMode", false}, {"buddy", true}, {"buddyPlay", false},
                      {"buddySize", 56.0}, {"buddyX", 94.0},   {"buddyY", 93.0}};
    Motion m;
    m.ball = {1200, 420};
    m.move({200, 420}, 0.0);
    CatStep s0 = stepCat(m, style, 0.0, {1920, 1080});
    stepBuddy(m, style, 0.0, {1920, 1080}, -1);
    ASSERT_TRUE(s0.stalking);
    if (m.stalkProp[0].active) {
        EXPECT_TRUE(m.stalkProp[0].kind == 4 || m.stalkProp[0].kind == 5);
    }
    ASSERT_TRUE(m.buddyAtDesk);

    // Enter fullscreen -> both cats trot snugly into the bottom-left corner and props vanish.
    m.fullscreenActive = true;
    double t = 0.0;
    CatStep s{};
    BuddyStep b{};
    for (int i = 1; i <= 220; ++i) {
        t = i * 0.016;
        s = stepCat(m, style, t, {1920, 1080});
        b = stepBuddy(m, style, t, {1920, 1080}, -1);
    }
    EXPECT_TRUE(m.movieActive);
    EXPECT_FALSE(m.stalkProp[0].active);
    EXPECT_TRUE(s.watchingMovie);
    EXPECT_TRUE(b.watchingMovie);
    EXPECT_FALSE(m.buddyAtDesk);
    EXPECT_LT(m.catPos.x(), 200.0);
    EXPECT_GT(m.catPos.y(), 960.0);
    EXPECT_GT(m.buddyPos.x(), m.catPos.x() + 30.0);
    EXPECT_LT(m.buddyPos.x(), 260.0);
    EXPECT_GT(m.buddyPos.y(), 960.0);
    EXPECT_FALSE(s.pettingHead);
    EXPECT_FALSE(s.bellyPlaying);
    EXPECT_FALSE(s.tugCursor);
    EXPECT_FALSE(s.stalking);

    // Scroll and close mouse hover over Cat #1 while fullscreen must never disrupt movie watching.
    m.roll = t;
    m.hasHandSpeed = true;
    m.handSpeed = 120.0;
    QPointF seatBefore = m.catPos;
    m.move(m.catPos + QPointF(0, -16.0), t + 0.016);
    CatStep hover = stepCat(m, style, t + 0.016, {1920, 1080});
    EXPECT_TRUE(hover.watchingMovie);
    EXPECT_FALSE(hover.pettingHead);
    EXPECT_FALSE(hover.bellyPlaying);
    EXPECT_FALSE(hover.tugCursor);
    EXPECT_NEAR(m.catPos.x(), seatBefore.x(), 2.0);
    EXPECT_NEAR(m.catPos.y(), seatBefore.y(), 2.0);

    // Exiting fullscreen while typing clears movieActive and sends Cat #2 back toward its desk.
    double distDeskBefore = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
    m.fullscreenActive = false;
    for (int i = 1; i <= 60; ++i) {
        t += 0.016;
        m.typedAt = t;
        s = stepCat(m, style, t, {1920, 1080});
        b = stepBuddy(m, style, t, {1920, 1080}, -1);
    }
    EXPECT_FALSE(m.movieActive);
    double distDeskAfter = std::hypot(m.buddyDesk.x() - m.buddyPos.x(), m.buddyDesk.y() - m.buddyPos.y());
    EXPECT_LT(distDeskAfter, distDeskBefore);

    // Manual movieMode switch activates movie mode even outside fullscreen.
    style["movieMode"] = true;
    for (int i = 1; i <= 220; ++i) {
        t += 0.016;
        s = stepCat(m, style, t, {1920, 1080});
        b = stepBuddy(m, style, t, {1920, 1080}, -1);
    }
    EXPECT_TRUE(m.movieActive);
    EXPECT_TRUE(s.watchingMovie);
    EXPECT_TRUE(b.watchingMovie);
    EXPECT_LT(m.catPos.x(), 200.0);
    EXPECT_GT(m.catPos.y(), 960.0);
}
/** @brief Stalking a far ball bounds leap-by-leap until close, then pounces onto the ball. */
TEST(Motion, FarBallStalkBoundsLeapByLeapBeforePounce) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", true}};
    Motion m;
    m.ball = {1350, 420};
    m.move({200, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawStalk = false, sawBound = false, sawPounce = false, sawInteract = false;
    int boundTicks = 0;
    double minBoundSpeed = 1e9, maxBoundSpeed = 0.0, pounceStartDist = 1e9;
    for (int i = 1; i <= 1000; ++i) {
        double t = i * 0.016;
        CatStep s = stepCat(m, style, t, {1920, 1080});
        double spd = std::hypot(m.catVel.x(), m.catVel.y());
        if (s.stalking)
            sawStalk = true;
        if (s.bounding) {
            sawBound = true;
            boundTicks++;
            minBoundSpeed = std::min(minBoundSpeed, spd);
            maxBoundSpeed = std::max(maxBoundSpeed, spd);
        }
        if (s.pouncing && !sawPounce) {
            sawPounce = true;
            pounceStartDist = std::hypot(m.ball.x() - m.catPos.x(), m.ball.y() - m.catPos.y());
        }
        if (s.batYarn || s.ballWrestling) {
            sawInteract = true;
            break;
        }
    }
    EXPECT_TRUE(sawStalk);
    EXPECT_TRUE(sawBound);
    EXPECT_GE(boundTicks * 0.016, 0.65);
    EXPECT_LT(maxBoundSpeed, 850.0);
    EXPECT_GE(maxBoundSpeed - minBoundSpeed, 150.0);
    EXPECT_TRUE(sawPounce);
    EXPECT_LE(pounceStartDist, 240.0);
    EXPECT_TRUE(sawInteract);
}
/** @brief Third companion cat follows mouse by default, desk cat follows mouse in buddyMode=1, and all 3 line up in Movie mode. */
TEST(Motion, ThreeCatsCompanionAndDeskFollowMouseAndMovie) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},
                      {"distance", 40.0},
                      {"idle", 20.0},
                      {"yarn", true},
                      {"freeRoam", true},
                      {"movieMode", false},
                      {"companion", true},
                      {"companionFreeRoam", false},
                      {"buddy", true},
                      {"buddyMode", 1},
                      {"buddyPlay", false},
                      {"buddySize", 56.0},
                      {"buddyX", 94.0},
                      {"buddyY", 93.0}};
    Motion m;
    m.ball = {1500, 300};
    m.move({350, 500}, 0.0);
    CatStep c1 = stepCat(m, style, 0.0, {1920, 1080});
    BuddyStep c2 = stepCompanion(m, style, 0.0, {1920, 1080}, -1, -1);
    BuddyStep b = stepBuddy(m, style, 0.0, {1920, 1080}, -1, -1);
    ASSERT_TRUE(m.cat2Ready);
    ASSERT_TRUE(m.buddyReady);
    EXPECT_TRUE(c2.followingMouse);
    EXPECT_TRUE(b.followingMouse);
    EXPECT_FALSE(m.buddyAtDesk);

    // Move pointer across the screen -> both Companion and Desk cat chase the pointer!
    double t = 0.0;
    m.move({1150, 420}, 0.016);
    for (int i = 1; i <= 180; ++i) {
        t = i * 0.016;
        c1 = stepCat(m, style, t, {1920, 1080});
        c2 = stepCompanion(m, style, t, {1920, 1080}, c1.ballWrestling ? c1.holdBallIdx : -1, -1);
        b = stepBuddy(m, style, t, {1920, 1080}, c1.ballWrestling ? c1.holdBallIdx : -1,
                      c2.ballWrestling ? c2.holdBallIdx : -1);
    }
    EXPECT_LT(std::hypot(m.pos.x() - m.cat2Pos.x(), m.pos.y() - m.cat2Pos.y()), 140.0);
    EXPECT_LT(std::hypot(m.pos.x() - m.buddyPos.x(), m.pos.y() - m.buddyPos.y()), 160.0);
    EXPECT_GT(std::hypot(m.cat2Pos.x() - m.buddyPos.x(), m.cat2Pos.y() - m.buddyPos.y()), 20.0);

    // Switch Companion to free roam -> it stalks a far ball (pure stealth or box/laser only).
    style["companionFreeRoam"] = true;
    m.ball = {1700, 820};
    m.ballThrownTimeRef(0) = t;
    bool c2Stalked = false;
    for (int i = 1; i <= 40; ++i) {
        t += 0.016;
        c2 = stepCompanion(m, style, t, {1920, 1080}, -1, -1);
        if (c2.stalking) {
            c2Stalked = true;
            if (m.stalkProp[2].active) {
                EXPECT_TRUE(m.stalkProp[2].kind == 4 || m.stalkProp[2].kind == 5);
            }
        }
    }
    EXPECT_FALSE(c2.followingMouse);
    EXPECT_TRUE(c2Stalked);

    // Movie mode -> all 3 cats line up side by side in the bottom-left corner without overlapping.
    style["movieMode"] = true;
    for (int i = 1; i <= 260; ++i) {
        t += 0.016;
        c1 = stepCat(m, style, t, {1920, 1080});
        c2 = stepCompanion(m, style, t, {1920, 1080}, -1, -1);
        b = stepBuddy(m, style, t, {1920, 1080}, -1, -1);
    }
    EXPECT_TRUE(c1.watchingMovie);
    EXPECT_TRUE(c2.watchingMovie);
    EXPECT_TRUE(b.watchingMovie);
    EXPECT_FALSE(m.stalkProp[2].active);
    EXPECT_GT(m.catPos.y(), 960.0);
    EXPECT_GT(m.cat2Pos.y(), 960.0);
    EXPECT_GT(m.buddyPos.y(), 960.0);
    EXPECT_GT(m.cat2Pos.x(), m.catPos.x() + 35.0);
    EXPECT_GT(m.buddyPos.x(), m.cat2Pos.x() + 35.0);
    EXPECT_LT(m.buddyPos.x(), 260.0);
}
/** @brief Desk cat (buddyMode=0) stays at its desk, tracks the mouse with its gaze when not typing, and turns back to monitor on keys. */
TEST(Motion, BuddyWatchesMouseFromDeskWhenNotTypingAndTypesOnKey) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},     {"distance", 40.0}, {"idle", 20.0},
                      {"yarn", true},     {"freeRoam", true}, {"buddy", true},
                      {"buddyMode", 0},   {"buddyPlay", false}, {"buddySize", 56.0},
                      {"buddyX", 50.0},   {"buddyY", 60.0}};
    Motion m;
    m.move({960, 648}, 0.0);
    stepBuddy(m, style, 0.0, {1920, 1080}, -1, -1);
    ASSERT_TRUE(m.buddyReady);
    EXPECT_TRUE(m.buddyAtDesk);

    // Move mouse to upper-right while NOT typing -> stays seated at desk, swivels gaze right.
    double t = 0.0;
    m.move({1650, 220}, 0.016);
    for (int i = 1; i <= 80; ++i) {
        t = i * 0.016;
        stepBuddy(m, style, t, {1920, 1080}, -1, -1);
    }
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_EQ(m.buddyPos, m.buddyDesk);
    double rightHeading = m.buddyHeading;

    // Move mouse to bottom-left while NOT typing -> stays seated at desk, swivels gaze left.
    m.move({220, 920}, t + 0.016);
    for (int i = 1; i <= 80; ++i) {
        t += 0.016;
        stepBuddy(m, style, t, {1920, 1080}, -1, -1);
    }
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_EQ(m.buddyPos, m.buddyDesk);
    double leftHeading = m.buddyHeading;
    EXPECT_GT(std::abs(std::remainder(rightHeading - leftHeading, 6.283185307)), 0.35);

    // Start typing -> turns head/body back toward the monitor (-2.35 rad) while remaining at desk.
    for (int i = 1; i <= 80; ++i) {
        t += 0.016;
        if (i % 10 == 1)
            m.typedAt = t;
        stepBuddy(m, style, t, {1920, 1080}, -1, -1);
    }
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_LT(std::abs(std::remainder(m.buddyHeading + 2.35, 6.283185307)), 0.15);

    // Stop typing (> 2.5s) and move mouse to upper-right -> resumes watching the mouse from its desk.
    t += 2.6;
    m.move({1700, 180}, t);
    for (int i = 1; i <= 80; ++i) {
        t += 0.016;
        stepBuddy(m, style, t, {1920, 1080}, -1, -1);
    }
    EXPECT_TRUE(m.buddyAtDesk);
    EXPECT_GT(std::abs(std::remainder(m.buddyHeading + 2.35, 6.283185307)), 0.35);
}
/** @brief Free-roaming cat climbs onto the raised pond rim, perches, splashes, dismounts, and supports multiple ponds/hiding. */
TEST(Motion, CatClimbsOntoPondRimPerchesHighAndSupportsMultiplePonds) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true},
                      {"freeRoam", true}, {"pondEnabled", true}, {"pondCount", 3}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({460, 640}, 0.0, 1.0);
    m.pondAt(1).persistent = true;
    m.pondAt(1).spawn({1420, 280}, 0.0, 0.8);
    m.pondAt(2).persistent = true;
    m.pondAt(2).spawn({420, 280}, 0.0, 1.3);
    EXPECT_EQ(m.activePondCount(), 3);
    EXPECT_NEAR(m.pondAt(1).scale, 0.8, 1e-3);
    EXPECT_NEAR(m.pondAt(2).scale, 1.3, 1e-3);

    m.ball = {1200, 520};
    m.ball2.pos = {1360, 720};
    m.ball2.style = 1;
    m.ball2Ready = true;
    m.move({200, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawClimb = false, sawPerch = false, sawSplash = false, sawDismountAfterPerch = false;
    bool leftPond = false;
    for (int i = 1; i <= 7500; ++i) {
        double nt = i * 0.016;
        m.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m, style, nt, {1920, 1080});
        if (s.batYarn) {
            m.ballVelRef(s.batBallIdx) = s.batDir * (s.batStyle == 1 ? 210.0 : 520.0);
            m.ballVertVelRef(s.batBallIdx) = s.batStyle == 1 ? 50.0 : 260.0;
        }
        if (s.pondClimbing && !sawPerch)
            sawClimb = true;
        if (s.pondPerched)
            sawPerch = true;
        if (s.pondSplash)
            sawSplash = true;
        if (sawPerch && s.pondClimbing)
            sawDismountAfterPerch = true;
        if (sawDismountAfterPerch && !s.atPond) {
            leftPond = true;
            break;
        }
    }
    EXPECT_TRUE(sawClimb);
    EXPECT_TRUE(sawPerch);
    EXPECT_TRUE(sawSplash);
    EXPECT_TRUE(sawDismountAfterPerch);
    EXPECT_TRUE(leftPond);

    // Every active pond steps independently and emits ambient ripples.
    double maxR1 = -10, maxR2 = -10;
    for (const auto &rp : m.pondAt(1).ripples)
        maxR1 = std::max(maxR1, rp.bornAt);
    for (const auto &rp : m.pondAt(2).ripples)
        maxR2 = std::max(maxR2, rp.bornAt);
    EXPECT_GT(maxR1, 1.0);
    EXPECT_GT(maxR2, 1.0);

    // Hiding ponds exits cleanly without getting stuck.
    style["pondEnabled"] = false;
    for (int pi = 0; pi < Motion::kMaxPonds; ++pi)
        m.pondAt(pi).active = false;
    EXPECT_EQ(m.activePondCount(), 0);
    for (int i = 0; i < 60; ++i) {
        CatStep s = stepCat(m, style, 200.0 + i * 0.016, {1920, 1080});
        EXPECT_FALSE(s.atPond);
        EXPECT_FALSE(s.pondClimbing);
        EXPECT_FALSE(s.pondPerched);
    }
}
/** @brief 2 or 3 free-roaming cats gather and perch at the same koi pond simultaneously in distinct rim slots facing inward. */
TEST(Motion, MultipleCatsPlayAtSameKoiPondTogetherWithoutConflict) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0},
                      {"distance", 40.0},
                      {"idle", 20.0},
                      {"yarn", true},
                      {"freeRoam", true},
                      {"companion", true},
                      {"companionFreeRoam", true},
                      {"buddy", true},
                      {"buddyMode", 2},
                      {"buddyPlay", true},
                      {"buddySize", 48.0},
                      {"pondEnabled", true},
                      {"pondCount", 1}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({760, 560}, 0.0, 1.0);
    m.ball = {1350, 320};
    m.ball2.pos = {1520, 720};
    m.ball2.style = 1;
    m.ball2Ready = true;
    m.move({200, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    stepBuddy(m, style, 0.0, {1920, 1080}, -1, -1);
    stepCompanion(m, style, 0.0, {1920, 1080}, -1, -1);

    bool sawMultiPerch = false;
    int maxSimultaneous = 0;
    for (int i = 1; i <= 7500; ++i) {
        double nt = i * 0.016;
        m.bounceBalls({1920, 1080}, 0.016);
        CatStep c1 = stepCat(m, style, nt, {1920, 1080});
        BuddyStep c2 = stepCompanion(m, style, nt, {1920, 1080}, c1.ballWrestling ? c1.holdBallIdx : -1, -1);
        BuddyStep b = stepBuddy(m, style, nt, {1920, 1080}, c1.ballWrestling ? c1.holdBallIdx : -1,
                                c2.ballWrestling ? c2.holdBallIdx : -1);
        if (c1.batYarn) {
            m.ballVelRef(c1.batBallIdx) = c1.batDir * (c1.batStyle == 1 ? 210.0 : 520.0);
            m.ballVertVelRef(c1.batBallIdx) = c1.batStyle == 1 ? 50.0 : 260.0;
        } else if (c2.batYarn) {
            m.ballVelRef(c2.batBallIdx) = c2.batDir * (c2.batStyle == 1 ? 210.0 : 520.0);
            m.ballVertVelRef(c2.batBallIdx) = c2.batStyle == 1 ? 50.0 : 260.0;
        } else if (b.batYarn) {
            m.ballVelRef(b.batBallIdx) = b.batDir * (b.batStyle == 1 ? 210.0 : 520.0);
            m.ballVertVelRef(b.batBallIdx) = b.batStyle == 1 ? 50.0 : 260.0;
        }
        int perchedCount = (c1.pondPerched ? 1 : 0) + (b.pondPerched ? 1 : 0) + (c2.pondPerched ? 1 : 0);
        if (perchedCount > maxSimultaneous)
            maxSimultaneous = perchedCount;
        if (perchedCount >= 2) {
            std::vector<int> rimSlots;
            std::vector<QPointF> pos;
            std::vector<double> headings;
            if (c1.pondPerched) {
                EXPECT_EQ(m.pondCatPond[0], 0);
                rimSlots.push_back(m.pondCatSlot[0]);
                pos.push_back(m.catPos);
                headings.push_back(m.catHeading);
            }
            if (b.pondPerched) {
                EXPECT_EQ(m.pondCatPond[1], 0);
                rimSlots.push_back(m.pondCatSlot[1]);
                pos.push_back(m.buddyPos);
                headings.push_back(m.buddyHeading);
            }
            if (c2.pondPerched) {
                EXPECT_EQ(m.pondCatPond[2], 0);
                rimSlots.push_back(m.pondCatSlot[2]);
                pos.push_back(m.cat2Pos);
                headings.push_back(m.cat2Heading);
            }
            for (size_t a = 0; a < rimSlots.size(); ++a) {
                QPointF toC = m.pond.pos - pos[a];
                double dot = std::cos(headings[a]) * toC.x() - std::sin(headings[a]) * toC.y();
                EXPECT_GT(dot, 0.0);
                for (size_t d = a + 1; d < rimSlots.size(); ++d) {
                    EXPECT_NE(rimSlots[a], rimSlots[d]);
                    EXPECT_GE(std::hypot(pos[a].x() - pos[d].x(), pos[a].y() - pos[d].y()), 65.0);
                }
            }
            sawMultiPerch = true;
            break;
        }
    }
    EXPECT_TRUE(sawMultiPerch);
    EXPECT_GE(maxSimultaneous, 2);
}

/** @brief Top-shelf cats stay on shelfY, keep props clear of the center clock zone, shove props off to bounce and poof, and hide in Movie mode. */
TEST(Motion, ShelfCatsPushPropsOffAndFloorCatsReact) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", false},
                      {"shelfCats", true}, {"shelfCatCount", 3}, {"shelfY", 32.0}, {"shelfSize", 42.0},
                      {"movieMode", false}};
    Motion m;
    m.move({600, 500}, 0.0);
    stepShelf(m, style, 0.0, {1920, 1080});
    stepCat(m, style, 0.0, {1920, 1080});
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(m.shelfCats[i].active);
        EXPECT_DOUBLE_EQ(m.shelfCats[i].pos.y(), 32.0);
    }

    bool sawWobble = false, sawFall = false, sawBounce = false, sawPoof = false, sawGoneAfterPoof = false;
    bool sawFallLanded = false;
    int trackedPoofIdx = -1;
    for (int step = 1; step <= 1600; ++step) {
        double t = step * 0.016;
        ShelfStep ss = stepShelf(m, style, t, {1920, 1080});
        stepCat(m, style, t, {1920, 1080});
        if (ss.propBounced)
            sawBounce = true;
        if (m.lastFallLanded)
            sawFallLanded = true;
        for (int pi = 0; pi < Motion::kMaxShelfProps; ++pi) {
            const ShelfProp &sp = m.shelfProps[pi];
            if (!sp.active) {
                if (pi == trackedPoofIdx)
                    sawGoneAfterPoof = true;
                continue;
            }
            if (sp.state == ShelfProp::State::resting || sp.state == ShelfProp::State::wobbling) {
                EXPECT_TRUE(sp.pos.x() <= 1920.0 * .41 || sp.pos.x() >= 1920.0 * .59)
                    << "Shelf prop spawned inside center clock notch at x=" << sp.pos.x();
            }
            if (sp.state == ShelfProp::State::wobbling)
                sawWobble = true;
            if (sp.state == ShelfProp::State::falling)
                sawFall = true;
            if (sp.state == ShelfProp::State::poofing) {
                sawPoof = true;
                trackedPoofIdx = pi;
            }
        }
        if (sawWobble && sawFall && sawBounce && sawPoof && sawGoneAfterPoof)
            break;
    }
    EXPECT_TRUE(sawWobble);
    EXPECT_TRUE(sawFall);
    EXPECT_TRUE(sawBounce);
    EXPECT_TRUE(sawPoof);
    EXPECT_TRUE(sawGoneAfterPoof);
    EXPECT_GE(m.lastFallAt, 0.0);
    EXPECT_TRUE(sawFallLanded);

    style["movieMode"] = true;
    stepShelf(m, style, 30.0, {1920, 1080});
    for (int i = 0; i < 3; ++i)
        EXPECT_FALSE(m.shelfCats[i].active);
    for (int i = 0; i < Motion::kMaxShelfProps; ++i)
        EXPECT_FALSE(m.shelfProps[i].active);
}

/** @brief Top-shelf cats walk deliberately, slow during narrow-rail 180-degree pivots, and stay clamped to shelfY. */
TEST(Motion, ShelfCatEdgeWalkZeroSlipAndTurnPivot) {
    resetCatTiming();
    QVariantMap style{{"size", 48.0}, {"distance", 40.0}, {"idle", 20.0}, {"yarn", true}, {"freeRoam", false},
                      {"shelfCats", true}, {"shelfCatCount", 3}, {"shelfY", 32.0}, {"shelfSize", 42.0},
                      {"movieMode", false}};
    Motion m;
    m.move({960, 540}, 0.0);
    stepShelf(m, style, 0.0, {1920, 1080});
    for (int step = 1; step <= 400; ++step) {
        double t = step * 0.016;
        stepShelf(m, style, t, {1920, 1080});
        for (int i = 0; i < 3; ++i) {
            const ShelfCat &sc = m.shelfCats[i];
            ASSERT_TRUE(sc.active);
            EXPECT_DOUBLE_EQ(sc.pos.y(), 32.0);
            EXPECT_GE(sc.pos.x(), 44.0);
            EXPECT_LE(sc.pos.x(), 1876.0);
            EXPECT_LE(std::abs(sc.vel.x()), 80.0);
            if ((sc.state == 0 || sc.state == 2) && std::abs(std::cos(sc.heading)) < 0.5) {
                EXPECT_LT(std::abs(sc.vel.x()), 35.0);
            }
        }
    }
}

/** @brief Each built-in shelf cat, companion cat, and window prop resizes independently. */
TEST(Motion, IndividualCatSizesAndWindowPropResize) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},        {"companion", true},  {"companionSize", 88.0},
                      {"distance", 40.0},    {"idle", 20.0},       {"yarn", true},
                      {"freeRoam", false},   {"shelfCats", true},  {"shelfCatCount", 3},
                      {"shelfY", 32.0},      {"shelfSize", 42.0},  {"shelfSize0", 30.0},
                      {"shelfSize1", 52.0},  {"shelfSize2", 74.0}, {"shelfPropSize", 150.0},
                      {"movieMode", false}};
    Motion m;
    m.move({500, 500}, 0.0);
    stepShelf(m, style, 0.0, {1920, 1080});
    stepCompanion(m, style, 0.0, {1920, 1080}, -1, -1);
    ASSERT_TRUE(m.shelfCats[0].active && m.shelfCats[1].active && m.shelfCats[2].active);
    EXPECT_DOUBLE_EQ(m.shelfCats[0].sizePx, 30.0);
    EXPECT_DOUBLE_EQ(m.shelfCats[1].sizePx, 52.0);
    EXPECT_DOUBLE_EQ(m.shelfCats[2].sizePx, 74.0);
    int activeProps = 0;
    for (const auto &sp : m.shelfProps) {
        if (sp.active) {
            ++activeProps;
            EXPECT_DOUBLE_EQ(sp.scale, 1.5);
        }
    }
    EXPECT_GE(activeProps, 1);

    // Changing shelfSize0 does not disturb sibling shelf cats or prop scale.
    style["shelfSize0"] = 66.0;
    stepShelf(m, style, 0.016, {1920, 1080});
    EXPECT_DOUBLE_EQ(m.shelfCats[0].sizePx, 66.0);
    EXPECT_DOUBLE_EQ(m.shelfCats[1].sizePx, 52.0);
    EXPECT_DOUBLE_EQ(m.shelfCats[2].sizePx, 74.0);
}

/** @brief Manually added floor and window-edge cats activate, resize, enter Movie mode, and remove cleanly. */
TEST(Motion, ManualExtraFloorAndWindowCatsLifecycle) {
    resetCatTiming();
    QVariantList extra;
    extra.append(QVariantMap{{"id", 1}, {"preset", 2}, {"role", QStringLiteral("roam")}, {"size", 80}});
    extra.append(QVariantMap{{"id", 2}, {"preset", 4}, {"role", QStringLiteral("follow")}, {"size", 44}});
    extra.append(QVariantMap{{"id", 3}, {"preset", 6}, {"role", QStringLiteral("shelf")}, {"size", 60}});
    QVariantMap style{{"size", 64.0},          {"distance", 40.0},     {"idle", 20.0},
                      {"yarn", true},          {"freeRoam", false},    {"shelfCats", true},
                      {"shelfCatCount", 3},    {"shelfY", 32.0},       {"shelfSize", 42.0},
                      {"shelfPropSize", 100},  {"movieMode", false},   {"extraCats", extra}};

    Motion m;
    m.ball = {960, 540};
    m.move({400, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    stepShelf(m, style, 0.0, {1920, 1080});
    stepExtraFloorCats(m, style, 0.0, {1920, 1080});

    ASSERT_TRUE(m.shelfCats[3].active);
    EXPECT_DOUBLE_EQ(m.shelfCats[3].sizePx, 60.0);
    EXPECT_EQ(m.shelfCats[3].extraIdx, 2);
    ASSERT_TRUE(m.extraFloorCats[0].active);
    ASSERT_TRUE(m.extraFloorCats[1].active);
    EXPECT_TRUE(m.extraFloorCats[0].freeRoam);
    EXPECT_FALSE(m.extraFloorCats[1].freeRoam);
    EXPECT_DOUBLE_EQ(m.extraFloorCats[0].sizePx, 80.0);
    EXPECT_DOUBLE_EQ(m.extraFloorCats[1].sizePx, 44.0);

    // Step forward: follow cat approaches pointer; roam cat moves freely.
    for (int i = 1; i <= 120; ++i) {
        double t = i * 0.016;
        stepShelf(m, style, t, {1920, 1080});
        stepExtraFloorCats(m, style, t, {1920, 1080});
    }
    EXPECT_LT(std::hypot(m.extraFloorCats[1].pos.x() - m.pos.x(), m.extraFloorCats[1].pos.y() - m.pos.y()),
              150.0);

    // Movie mode hides window-edge cats and moves extra floor cats toward bottom-left.
    style["movieMode"] = true;
    for (int i = 121; i <= 340; ++i) {
        double t = i * 0.016;
        stepShelf(m, style, t, {1920, 1080});
        stepExtraFloorCats(m, style, t, {1920, 1080});
    }
    EXPECT_FALSE(m.shelfCats[3].active);
    EXPECT_LT(m.extraFloorCats[0].pos.x(), 400.0);
    EXPECT_GT(m.extraFloorCats[0].pos.y(), 950.0);

    // Removing the extra window cat and one floor cat cleans up cleanly.
    extra.removeAt(2);
    extra.removeAt(0);
    style["extraCats"] = extra;
    style["movieMode"] = false;
    stepShelf(m, style, 6.0, {1920, 1080});
    stepExtraFloorCats(m, style, 6.0, {1920, 1080});
    EXPECT_FALSE(m.shelfCats[3].active);
    EXPECT_TRUE(m.extraFloorCats[0].active);
    EXPECT_FALSE(m.extraFloorCats[1].active);
    EXPECT_FALSE(m.extraFloorCats[0].freeRoam);
}

/** @brief Cats stalking, creeping, bounding, or pouncing never stand on top of koi pond water. */
TEST(Motion, StalkingCatNeverStandsOnKoiPond) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},        {"distance", 40.0},   {"idle", 20.0},
                      {"yarn", true},        {"freeRoam", true},   {"pondEnabled", true},
                      {"pondCount", 2},      {"buddy", false}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({640, 420}, 0.0, 1.0);
    m.extraPonds[0].persistent = true;
    m.extraPonds[0].spawn({260, 880}, 0.0, 1.0);
    m.ball = {1280, 420};
    m.move({300, 420}, 0.0);
    stepCat(m, style, 0.0, {1920, 1080});
    bool sawStalkOrRush = false;
    for (int i = 1; i <= 1200; ++i) {
        double t = i * 0.016;
        m.bounceBalls({1920, 1080}, 0.016);
        CatStep s = stepCat(m, style, t, {1920, 1080});
        if (s.stalking || s.bounding || s.pouncing)
            sawStalkOrRush = true;
        if (!s.atPond) {
            for (int pi = 0; pi < 2; ++pi) {
                const KoiPond &pd = m.pondAt(pi);
                double nx = (m.catPos.x() - pd.pos.x()) / (pd.rx * pd.scale);
                double ny = (m.catPos.y() - pd.pos.y()) / (pd.ry * pd.scale);
                EXPECT_GE(nx * nx + ny * ny, 1.0)
                    << "Cat entered pond " << pi << " at t=" << t << " stalking=" << s.stalking;
                if (m.stalkProp[0].active && m.stalkProp[0].kind == 4) {
                    double bx = (m.stalkProp[0].pos.x() - pd.pos.x()) / (pd.rx * pd.scale);
                    double by = (m.stalkProp[0].pos.y() - pd.pos.y()) / (pd.ry * pd.scale);
                    EXPECT_GE(bx * bx + by * by, 1.0)
                        << "Cardboard box entered pond " << pi << " at t=" << t;
                }
            }
        }
        if (s.batYarn) {
            m.ballVelRef(s.batBallIdx) = s.batDir * 260.0;
            m.ballVertVelRef(s.batBallIdx) = 60.0;
        }
    }
    EXPECT_TRUE(sawStalkOrRush);
}

/** @brief Cats walking toward or crossing around a koi pond never step onto interior water, and perch cleanly on stone rim. */
TEST(Motion, PondApproachAndPerchNeverStepOnWater) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},
                      {"distance", 40.0},
                      {"idle", 20.0},
                      {"yarn", true},
                      {"freeRoam", true},
                      {"companion", true},
                      {"companionFreeRoam", true},
                      {"pondEnabled", true},
                      {"pondCount", 1}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({960, 540}, 0.0, 1.4);
    m.catPos = {360, 540};
    m.catReady = true;
    m.cat2Pos = {1560, 540};
    m.cat2Ready = true;
    m.ball = {140, 920};
    m.ball2.pos = {1780, 920};
    m.ball2.style = 1;
    m.ball2Ready = true;
    m.demoForcePond[0] = true;
    m.demoForcePond[2] = true;
    m.move({200, 300}, 0.0);

    bool c1Perched = false, c2Perched = false;
    auto checkDry = [&](QPointF pt, const char *who, double t) {
        double wx = (pt.x() - m.pond.pos.x()) / (1.00 * m.pond.rx * m.pond.scale);
        double wy = (pt.y() - m.pond.pos.y()) / (0.70 * m.pond.ry * m.pond.scale);
        EXPECT_GE(wx * wx + wy * wy, 1.0) << who << " stepped on interior pond water at t=" << t
                                          << " pos=" << pt.x() << "," << pt.y();
    };
    for (int i = 0; i < 600; ++i) {
        double t = i * 0.016;
        CatStep c1 = stepCat(m, style, t, {1920, 1080});
        BuddyStep c2 = stepCompanion(m, style, t, {1920, 1080}, -1, -1);
        checkDry(m.catPos, "Main", t);
        checkDry(m.cat2Pos, "Companion", t);
        if (c1.pondPerched)
            c1Perched = true;
        if (c2.pondPerched)
            c2Perched = true;
    }
    EXPECT_TRUE(c1Perched);
    EXPECT_TRUE(c2Perched);
}

/** @brief Free-roaming cats run the full ethology play-fight cycle (lockOn -> crabHop -> boxSwat -> tumble -> pause -> chaseRev) while avoiding ponds. */
TEST(Motion, CatsPlayFightFullSequenceWithRoleReversalAndPondAvoidance) {
    resetCatTiming();
    QVariantMap style{{"size", 64.0},
                      {"distance", 40.0},
                      {"idle", 20.0},
                      {"yarn", true},
                      {"freeRoam", true},
                      {"companion", true},
                      {"companionFreeRoam", true},
                      {"pondEnabled", true},
                      {"pondCount", 1}};
    Motion m;
    m.pond.persistent = true;
    m.pond.spawn({960, 320}, 0.0, 1.0);
    m.catPos = {740, 660};
    m.catReady = true;
    m.cat2Pos = {1040, 660};
    m.cat2Ready = true;
    m.ball = {200, 920};
    m.ball2.pos = {1720, 920};
    m.ball2.style = 1;
    m.ball2Ready = true;
    m.playFight.demoForceTrigger = true;
    m.move({300, 200}, 0.0);

    std::vector<PlayFight::Phase> visited;
    bool sawSwat = false;
    bool endedCleanly = false;
    int initialTop = -1;
    bool sawRoleReverse = false;
    for (int i = 0; i < 800; ++i) {
        double t = i * 0.016;
        CatStep c1 = stepCat(m, style, t, {1920, 1080});
        BuddyStep c2 = stepCompanion(m, style, t, {1920, 1080}, -1, -1);
        (void)c2;
        ASSERT_FALSE(std::isnan(m.catPos.x()) || std::isnan(m.catPos.y()));
        ASSERT_FALSE(std::isnan(m.cat2Pos.x()) || std::isnan(m.cat2Pos.y()));
        if (m.playFight.active) {
            if (initialTop < 0)
                initialTop = m.playFight.topCat;
            if (m.playFight.phase == PlayFight::Phase::chaseRev && m.playFight.topCat != initialTop)
                sawRoleReverse = true;
            if (visited.empty() || visited.back() != m.playFight.phase)
                visited.push_back(m.playFight.phase);
            double sep = std::hypot(m.catPos.x() - m.cat2Pos.x(), m.catPos.y() - m.cat2Pos.y());
            EXPECT_GT(sep, 12.0) << "Play-fight cats collapsed together at t=" << t;
            // Neither cat may step onto koi pond water while play-fighting or chasing.
            double wx1 = (m.catPos.x() - m.pond.pos.x()) / (1.00 * m.pond.rx * m.pond.scale);
            double wy1 = (m.catPos.y() - m.pond.pos.y()) / (0.70 * m.pond.ry * m.pond.scale);
            double wx2 = (m.cat2Pos.x() - m.pond.pos.x()) / (1.00 * m.pond.rx * m.pond.scale);
            double wy2 = (m.cat2Pos.y() - m.pond.pos.y()) / (0.70 * m.pond.ry * m.pond.scale);
            EXPECT_GE(wx1 * wx1 + wy1 * wy1, 1.0);
            EXPECT_GE(wx2 * wx2 + wy2 * wy2, 1.0);
        } else if (!visited.empty() && m.playFight.phase == PlayFight::Phase::none) {
            endedCleanly = true;
        }
        if (c1.playFightSwat)
            sawSwat = true;
    }
    EXPECT_EQ(visited.size(), 6u);
    if (visited.size() == 6u) {
        EXPECT_EQ(visited[0], PlayFight::Phase::lockOn);
        EXPECT_EQ(visited[1], PlayFight::Phase::crabHop);
        EXPECT_EQ(visited[2], PlayFight::Phase::boxSwat);
        EXPECT_EQ(visited[3], PlayFight::Phase::tumble);
        EXPECT_EQ(visited[4], PlayFight::Phase::pause);
        EXPECT_EQ(visited[5], PlayFight::Phase::chaseRev);
    }
    EXPECT_TRUE(sawSwat);
    EXPECT_TRUE(sawRoleReverse);
    EXPECT_TRUE(endedCleanly);
}
