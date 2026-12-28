#include "backend.h"
#include "rig.h"
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QPainter>
#include <QString>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const QString outPath = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                     : QStringLiteral("/home/synapse/Documents/Cat_Cursor_Sprites/cat_style_ref.png");

    QFile file(QStringLiteral(":/styles.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        qCritical("Missing :/styles.json");
        return 1;
    }
    const QVariantList styles = QJsonDocument::fromJson(file.readAll()).toVariant().toList();
    auto findPreset = [&](const QString &id) -> QVariantMap {
        for (const auto &v : styles) {
            QVariantMap m = v.toMap();
            if (m.value("id").toString() == id)
                return m;
        }
        return styles.first().toMap();
    };

    QVariantMap marmalade = findPreset(QStringLiteral("marmalade"));
    marmalade["size"] = 64.0;
    marmalade["whiteOutline"] = false;

    QVariantMap midnight = findPreset(QStringLiteral("midnight"));
    midnight["size"] = 64.0;
    midnight["whiteOutline"] = false;

    QVariantMap base = marmalade;
    base["size"] = 64.0;
    base["distance"] = 40.0;
    base["idle"] = 60.0;
    base["yarn"] = false;
    base["freeRoam"] = false;
    base["movieMode"] = false;
    base["companion"] = true;
    base["companionFreeRoam"] = false;
    base["buddy"] = true;
    base["buddyMode"] = 0;
    base["buddyPlay"] = false;
    base["buddySize"] = 64.0;
    base["whiteOutline"] = false;

    // Warm neutral backdrop with ZERO text so AI Studio never leaks labels into sprites.
    QImage canvas(1024, 512, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor("#F4F3EF"));
    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    auto drawSlot = [&](int cx, int cy, double scale, auto &&fn) {
        p.save();
        p.translate(cx, cy);
        p.scale(scale, scale);
        fn();
        p.restore();
    };

    // 1) Marmalade Tabby (walking pose)
    Motion mWalk;
    mWalk.velocity = {40, 0};
    drawSlot(138, 308, 2.85, [&] { renderRig(p, marmalade, mWalk, 0.35); });

    // 2) Midnight Black Cat (idle/sitting pose)
    Motion mStill;
    drawSlot(384, 308, 2.85, [&] { renderRig(p, midnight, mStill, 0.15); });

    // 3) Tuxedo Desk Cat with round glasses (live Buddy renderer)
    resetCatTiming();
    Motion mLive;
    mLive.move({500, 300}, 0.0);
    for (int i = 0; i < 8; ++i) {
        double t = i * 0.016;
        stepBuddy(mLive, base, t, {1000, 700}, -1, -1);
    }
    drawSlot(632, 308, 2.85, [&] { renderBuddy(p, base, mLive, 0.12); });

    // 4) Calico Companion Cat with collar (facing forward cleanly for style reference)
    QVariantMap calico = findPreset(QStringLiteral("calico"));
    calico["pattern"] = QStringLiteral("patches");
    calico["fur"] = QStringLiteral("FAF7F2");
    calico["fur2"] = QStringLiteral("D97A36");
    calico["eye"] = QStringLiteral("D9A43B");
    calico["pupil"] = QStringLiteral("171310");
    calico["inner"] = QStringLiteral("E9A7A7");
    calico["accessory"] = QStringLiteral("collar");
    calico["accessoryColor"] = QStringLiteral("E11D48");
    calico["size"] = 64.0;
    calico["whiteOutline"] = false;
    drawSlot(884, 308, 2.85, [&] { renderRig(p, calico, mStill, 0.25); });

    p.end();
    if (!canvas.save(outPath, "PNG")) {
        qCritical("Failed to save %s", qPrintable(outPath));
        return 1;
    }
    qInfo("Saved style reference: %s (%dx%d)", qPrintable(outPath), canvas.width(), canvas.height());
    return 0;
}
