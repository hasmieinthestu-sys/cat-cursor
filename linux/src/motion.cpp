#include "backend.h"
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
/** @brief Count deliberate left-right reversals like upstream Follower.cs.
 * Slow repeated strokes trigger petting (purr); fast shaking triggers a dizzy fall.
 */
void Motion::move(QPointF next, double now) {
    if (ready && next == pos)
        return;
    QPointF delta = ready ? next - pos : QPointF();
    if (pettingHead || bellyPlaying) {
        reversals.clear();
        runX = 0;
    } else {
        if (ready && delta.x() != 0) {
            double dx = delta.x();
            if (dx * dirX < 0) {
                if (std::abs(runX) > 14 && now - runStart < .6)
                    reversals.push_back({now, std::abs(runX) / std::max(.01, now - runStart)});
                runX = 0;
                runStart = now;
            }
            if (runX == 0)
                runStart = now - .016;
            runX += dx;
            dirX = dx;
        }
        std::erase_if(reversals, [now](const Reversal &r) { return now - r.at > 1.3; });
        if (reversals.size() >= 5 && now >= shakeCooldown && !leftDown) {
            double sum = 0;
            for (const auto &r : reversals)
                sum += r.speed;
            if (sum / reversals.size() > 1100)
                dizzy = now;
            else
                happy = now;
            reversals.clear();
            shakeCooldown = now + 3.0;
        }
    }
    velocity = delta;
    pos = next;
    last = now;
    ready = true;
}
static void stepOneBall(QPointF &pos, QPointF &vel, double &z, double &vz, double &rollX, double &rollY,
                        QPointF limit, double dt) {
    if (z > 0 || vz != 0) {
        vz -= 1350.0 * dt;
        z += vz * dt;
        if (z <= 0) {
            z = 0;
            vz = std::abs(vz) < 85.0 ? 0.0 : -vz * .58;
        }
    }
    pos += vel * dt;
    for (int i = 0; i < 2; ++i) {
        double &x = i ? pos.ry() : pos.rx();
        double &v = i ? vel.ry() : vel.rx();
        double edge = i ? limit.y() : limit.x();
        if (x < 14 || x > edge - 14) {
            x = std::clamp(x, 14., edge - 14);
            v = std::abs(v) < 30 ? 0 : -v * .72;
        }
    }
    double drag = z > 1.0 ? .35 : 1.45;
    vel *= std::exp(-drag * dt);
    if (z == 0 && std::hypot(vel.x(), vel.y()) < 8.0)
        vel = {};
    rollX += vel.x() * dt / 14.0;
    rollY += vel.y() * dt / 14.0;
}
/** @brief 3D floor-space ball physics for ToyBall. */
void ToyBall::bounce(QPointF limit, double dt) {
    stepOneBall(pos, speed, z, vz, rollX, rollY, limit, dt);
}
/** @brief 3D floor-space ball physics: gravity acts on height Z while X/Y roll and bounce on all 4 walls. */
void Motion::bounce(QPointF limit, double dt) {
    stepOneBall(ball, speed, ballZ, ballVz, ballRollX, ballRollY, limit, dt);
}
/** @brief Advance both ungrabbed balls and resolve elastic 3D collisions between them. */
void Motion::bounceBalls(QPointF limit, double dt) {
    if (!grabbed)
        bounce(limit, dt);
    if (ball2Ready && !ball2.grabbed)
        ball2.bounce(limit, dt);
    if (!ball2Ready || grabbed || ball2.grabbed)
        return;
    double dx = ball2.pos.x() - ball.x();
    double dy = ball2.pos.y() - ball.y();
    double d = std::hypot(dx, dy);
    if (d < 28.0 && std::abs(ballZ - ball2.z) < 26.0) {
        double nx = d > 1e-4 ? dx / d : 1.0;
        double ny = d > 1e-4 ? dy / d : 0.0;
        double overlap = (28.0 - d) * .5;
        ball.rx() = std::clamp(ball.x() - nx * overlap, 14.0, std::max(14.0, limit.x() - 14.0));
        ball.ry() = std::clamp(ball.y() - ny * overlap, 14.0, std::max(14.0, limit.y() - 14.0));
        ball2.pos.rx() = std::clamp(ball2.pos.x() + nx * overlap, 14.0, std::max(14.0, limit.x() - 14.0));
        ball2.pos.ry() = std::clamp(ball2.pos.y() + ny * overlap, 14.0, std::max(14.0, limit.y() - 14.0));
        double relN = (ball2.speed.x() - speed.x()) * nx + (ball2.speed.y() - speed.y()) * ny;
        if (relN < 0) {
            constexpr double e = .82;
            double j = -(1.0 + e) * relN * .5;
            speed.rx() -= j * nx;
            speed.ry() -= j * ny;
            ball2.speed.rx() += j * nx;
            ball2.speed.ry() += j * ny;
            if (-relN > 140.0) {
                double hop = std::min(110.0, -relN * .14);
                ballVz = std::max(ballVz, hop);
                ball2.vz = std::max(ball2.vz, hop);
            }
        }
    }
}
/** @brief Spawn the koi pond and initialize 4 gentle swimming koi fish (all 4 species). */
void KoiPond::spawn(QPointF center, double now, double s) {
    auto *rng = QRandomGenerator::global();
    pos = center;
    scale = std::clamp(s, .65, 1.45);
    bornAt = now;
    lastVisitorAt = now;
    fadeOutAt = -10;
    lastPointerRippleAt = -10;
    nextSpoutRippleAt = now + 0.35;
    nextWakeRippleAt = now + 0.50;
    active = true;
    nextRipple = 0;
    for (auto &r : ripples)
        r = PondRipple{};
    const double baseAngles[4] = {0.25, 1.95, 3.35, -1.10};
    const double baseSizes[4] = {1.12, 0.94, 1.06, 0.98};
    for (int i = 0; i < 4; ++i) {
        double a = baseAngles[i] + (rng->generateDouble() - .5) * .35;
        double rad = .28 + rng->generateDouble() * .26;
        fish[i].x = std::cos(a) * rx * rad;
        fish[i].y = std::sin(a) * ry * rad;
        fish[i].heading = a + 1.57;
        fish[i].speed = 24.0 + rng->generateDouble() * 10.0;
        fish[i].turnTarget = (rng->generateDouble() - .5) * .6;
        fish[i].tailPhase = rng->generateDouble() * 6.28;
        fish[i].dartTimer = 0.0;
        fish[i].size = baseSizes[i];
        fish[i].colorKind = i;
    }
    addRipple(0, 0, now, 34.0, false);
}
/** @brief Spawn a concentric ripple (and startle nearby koi when splash is true). */
void KoiPond::addRipple(double lx, double ly, double now, double maxR, bool splash) {
    auto &r = ripples[nextRipple++ % int(ripples.size())];
    r.x = lx;
    r.y = ly;
    r.bornAt = now;
    r.maxR = maxR;
    r.splash = splash;
    if (splash) {
        for (auto &f : fish) {
            double dx = f.x - lx;
            double dy = f.y - ly;
            double d = std::hypot(dx, dy);
            if (d < 62.0) {
                f.dartTimer = .75;
                f.speed = 115.0;
                f.heading = d > 1.0 ? std::atan2(dy, dx) : (f.heading + 2.5);
            }
        }
    }
}
/** @brief Advance koi swimming, ripples, pointer splashes, and idle fade-out. */
void KoiPond::step(double now, double dt, QPointF pointerPos, double pointerSpd) {
    if (!active)
        return;
    if (!persistent) {
        if (fadeOutAt < 0 && now - lastVisitorAt > 4.0)
            fadeOutAt = now;
        if (fadeOutAt >= 0 && now - fadeOutAt >= .85) {
            active = false;
            fadeOutAt = -10;
            return;
        }
    } else {
        fadeOutAt = -10;
    }
    // Gentle ripple + scatter when cursor brushes quickly across the puddle
    double safeS = std::max(.5, scale);
    double plx = (pointerPos.x() - pos.x()) / safeS;
    double ply = (pointerPos.y() - pos.y()) / safeS;
    double pe = (plx * plx) / (rx * rx) + (ply * ply) / (ry * ry);
    if (pe < 1.0 && pointerSpd > 220.0 && now - lastPointerRippleAt > .25) {
        lastPointerRippleAt = now;
        addRipple(plx, ply, now, 30.0, true);
    }
    if (nextSpoutRippleAt < 0 || now >= nextSpoutRippleAt) {
        nextSpoutRippleAt = now + 0.85;
        addRipple(rx * .31, -ry * .23, now, 24.0, false);
    }
    double limX = rx * .74;
    double limY = ry * .74;
    auto *rng = QRandomGenerator::global();
    for (auto &f : fish) {
        if (f.dartTimer > 0) {
            f.dartTimer = std::max(0.0, f.dartTimer - dt);
            double targetSpd = f.dartTimer > 0 ? 115.0 : 28.0;
            f.speed += (targetSpd - f.speed) * (1.0 - std::exp(-3.8 * dt));
        } else {
            double cruise = 28.0;
            f.speed += (cruise - f.speed) * (1.0 - std::exp(-2.2 * dt));
            if (rng->generateDouble() < dt * .7)
                f.turnTarget = (rng->generateDouble() - .5) * 1.1;
        }
        double ell = (f.x * f.x) / (limX * limX) + (f.y * f.y) / (limY * limY);
        if (ell > .72) {
            double inward = std::atan2(-f.y, -f.x);
            double diff = std::remainder(inward - f.heading, 6.283185307);
            f.heading += diff * std::min(1.0, dt * (ell > 1.0 ? 5.2 : 2.8));
        } else {
            f.heading += f.turnTarget * dt;
        }
        f.x += std::cos(f.heading) * f.speed * dt;
        f.y += std::sin(f.heading) * f.speed * dt;
        double e2 = (f.x * f.x) / (limX * limX) + (f.y * f.y) / (limY * limY);
        if (e2 > 1.0) {
            double sc = 1.0 / std::sqrt(e2);
            f.x *= sc;
            f.y *= sc;
        }
        f.tailPhase += dt * (6.0 + f.speed * .14);
        if (nextWakeRippleAt < 0 || now >= nextWakeRippleAt) {
            double lx = f.x - std::cos(f.heading) * 11.0;
            double ly = f.y - std::sin(f.heading) * 11.0;
            addRipple(lx, ly, now, f.dartTimer > 0.25 ? 20.0 : 14.0, false);
            nextWakeRippleAt = now + (f.dartTimer > 0.25 ? 0.18 : 0.65);
        }
    }
}
