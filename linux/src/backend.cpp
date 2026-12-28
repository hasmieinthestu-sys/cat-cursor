#include "backend.h"
#include <QCoreApplication>
/** @brief Leave the event loop so the pointer guard restores the native cursor. */
void Backend::quitApp() { QCoreApplication::exit(0); }
#include <QColor>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QStandardPaths>

/** @brief Keep tests and offscreen previews independent of personal settings. */
Backend::Backend(bool persist) : saving(persist) {
    QFile file(":/styles.json");
    if (!file.open(QIODevice::ReadOnly))
        qFatal("event=presets_missing");
    styles = QJsonDocument::fromJson(file.readAll()).toVariant().toList();
    options = styles.first().toMap();
    options.insert(QVariantMap{{"size", 64},
                               {"volume", 0},
                               {"idle", 6},
                               {"yarn", true},
                               {"freeRoam", false},
                               {"movieMode", false},
                               {"companion", true},
                               {"companionFreeRoam", false},
                               {"companionSize", 64},
                               {"buddy", true},
                               {"buddyMode", 0},
                               {"buddyPlay", false},
                               {"buddySize", 56},
                               {"buddyX", 94.0},
                               {"buddyY", 93.0},
                               {"pondX", 18.0},
                               {"pondY", 80.0},
                               {"pondEnabled", true},
                               {"pondCount", 1},
                               {"pondSize", 100},
                               {"pondX1", 82.0},
                               {"pondY1", 26.0},
                               {"pondSize1", 100},
                               {"pondX2", 20.0},
                               {"pondY2", 26.0},
                               {"pondSize2", 100},
                               {"pondX3", 78.0},
                               {"pondY3", 72.0},
                               {"pondSize3", 100},
                               {"shelfCats", true},
                               {"shelfCatCount", 3},
                               {"shelfY", 32},
                               {"shelfSize", 42},
                               {"shelfSize0", 42},
                               {"shelfSize1", 42},
                               {"shelfSize2", 42},
                               {"shelfPropSize", 100},
                               {"extraCats", QVariantList{}},
                               {"index", 0},
                               {"image", ""},
                               {"replace", true},
                               {"distance", 40},
                               {"whiteOutline", false}});
    if (saving) {
        QSettings prefs("CatCursor", "Hyprland");
        styles.append(prefs.value("custom").toList());
        auto saved = prefs.value("settings").toMap();
        bool hasFreeRoam = saved.contains("freeRoam");
        bool hasCompanion = saved.contains("companion");
        bool hasCompanionSize = saved.contains("companionSize");
        bool hasBuddy = saved.contains("buddy");
        bool hasBuddyMode = saved.contains("buddyMode");
        bool hasPondEnabled = saved.contains("pondEnabled");
        bool hasPondCount = saved.contains("pondCount");
        bool hasPondSize = saved.contains("pondSize");
        bool hasShelfCats = saved.contains("shelfCats");
        bool hasShelfCatCount = saved.contains("shelfCatCount");
        bool hasShelfY = saved.contains("shelfY");
        bool hasShelfSize = saved.contains("shelfSize");
        bool hasShelfSize0 = saved.contains("shelfSize0");
        bool hasShelfSize1 = saved.contains("shelfSize1");
        bool hasShelfSize2 = saved.contains("shelfSize2");
        bool hasShelfPropSize = saved.contains("shelfPropSize");
        bool hasExtraCats = saved.contains("extraCats");
        options.insert(saved);
        if (!hasFreeRoam)
            options["yarn"] = true;
        if (!hasCompanion)
            options["companion"] = true;
        if (!hasCompanionSize)
            options["companionSize"] = options.value("size", 64);
        if (!hasBuddy)
            options["buddy"] = true;
        if (!hasBuddyMode && options.value("buddyPlay").toBool())
            options["buddyMode"] = 2;
        if (!hasPondEnabled)
            options["pondEnabled"] = true;
        if (!hasPondCount)
            options["pondCount"] = 1;
        if (!hasPondSize)
            options["pondSize"] = 100;
        if (!hasShelfCats)
            options["shelfCats"] = true;
        if (!hasShelfCatCount)
            options["shelfCatCount"] = 3;
        if (!hasShelfY)
            options["shelfY"] = 32;
        if (!hasShelfSize)
            options["shelfSize"] = 42;
        if (!hasShelfSize0)
            options["shelfSize0"] = options.value("shelfSize", 42);
        if (!hasShelfSize1)
            options["shelfSize1"] = options.value("shelfSize", 42);
        if (!hasShelfSize2)
            options["shelfSize2"] = options.value("shelfSize", 42);
        if (!hasShelfPropSize)
            options["shelfPropSize"] = 100;
        if (!hasExtraCats)
            options["extraCats"] = QVariantList{};
    }
}
/** @brief Persist both the active design and named copies. */
void Backend::publish() {
    if (saving) {
        QSettings prefs("CatCursor", "Hyprland");
        prefs.setValue("custom", styles.mid(18));
        prefs.setValue("settings", options);
        prefs.sync();
        if (prefs.status() != QSettings::NoError)
            qCritical("event=save_failed");
    }
    emit changed();
}
/** @brief Return display names in the same order as the preset selector. */
QStringList Backend::names() const {
    QStringList result;
    for (const auto &style : styles)
        result << style.toMap().value("name").toString();
    return result;
}
/** @brief Ignore stale selections from a rebuilt model. */
void Backend::choose(int index) {
    if (index < 0 || index >= styles.size())
        return;
    options["image"] = "";
    options.insert(styles[index].toMap());
    options["index"] = index;
    publish();
}
/** @brief Apply one of the known controls. */
void Backend::set(const QString &key, QVariant value) {
    if (!options.contains(key) || options[key] == value)
        return;
    options[key] = value;
    if (key == QStringLiteral("pondSize")) {
        options["pondSize1"] = value;
        options["pondSize2"] = value;
        options["pondSize3"] = value;
    } else if (key == QStringLiteral("shelfSize")) {
        options["shelfSize0"] = value;
        options["shelfSize1"] = value;
        options["shelfSize2"] = value;
    }
    publish();
}
/** @brief Save only character fields so switching designs never changes volume. */
void Backend::saveStyle(QString name) {
    if (name.trimmed().isEmpty())
        return;
    auto copy = options;
    for (auto k : {"index", "volume", "idle", "size", "yarn", "freeRoam", "movieMode", "companion",
                   "companionFreeRoam", "companionSize", "buddy", "buddyMode", "buddyPlay",
                   "buddySize", "buddyX", "buddyY", "pondX", "pondY", "pondEnabled", "pondCount", "pondSize",
                   "pondX1", "pondY1", "pondSize1", "pondX2", "pondY2", "pondSize2", "pondX3", "pondY3",
                   "pondSize3", "shelfCats", "shelfCatCount", "shelfY", "shelfSize",
                   "shelfSize0", "shelfSize1", "shelfSize2", "shelfPropSize", "extraCats",
                   "replace", "distance", "whiteOutline"})
        copy.remove(k);
    copy["name"] = name.trimmed();
    styles.append(copy);
    choose(styles.size() - 1);
}
/** @brief Randomize color and silhouette using a known working character. */
void Backend::surprise() {
    auto *rng = QRandomGenerator::global();
    choose(rng->bounded(18));
    for (auto k : {"fur", "fur2", "eye", "accessoryColor"})
        options[k] = QColor::fromHsv(rng->bounded(360), 165, 240).name().mid(1);
    publish();
}
/** @brief Add a manually controlled extra cat (capped at kMaxExtraCats), defaulting to the chosen preset. */
void Backend::addExtraCat(const QString &role) {
    QVariantList list = options.value("extraCats").toList();
    if (list.size() >= Motion::kMaxExtraCats)
        return;
    QString normRole = (role == QStringLiteral("follow") || role == QStringLiteral("shelf"))
                           ? role
                           : QStringLiteral("roam");
    int maxId = 0;
    for (const auto &v : list)
        maxId = std::max(maxId, v.toMap().value("id").toInt());
    int maxIdx = std::max(0, int(styles.size()) - 1);
    int preset = std::clamp(options.value("index", 0).toInt(), 0, maxIdx);
    if (!styles.isEmpty() && styles[preset].toMap().value("animal").toString() == QStringLiteral("picture"))
        preset = 0;
    int size = (normRole == QStringLiteral("shelf")) ? 42 : 56;
    list.append(QVariantMap{{"id", maxId + 1}, {"preset", preset}, {"role", normRole}, {"size", size}});
    options["extraCats"] = list;
    publish();
}
/** @brief Remove a manually added extra cat by list index. */
void Backend::removeExtraCat(int index) {
    QVariantList list = options.value("extraCats").toList();
    if (index < 0 || index >= list.size())
        return;
    list.removeAt(index);
    options["extraCats"] = list;
    publish();
}
/** @brief Update size, preset, or role for a manually added extra cat. */
void Backend::updateExtraCat(int index, const QString &field, QVariant value) {
    QVariantList list = options.value("extraCats").toList();
    if (index < 0 || index >= list.size())
        return;
    QVariantMap entry = list[index].toMap();
    QString role = entry.value("role", QStringLiteral("roam")).toString();
    if (field == QStringLiteral("size")) {
        int maxSz = (role == QStringLiteral("shelf")) ? 100 : 140;
        entry["size"] = std::clamp(value.toInt(), 24, maxSz);
    } else if (field == QStringLiteral("preset")) {
        int maxIdx = std::max(0, int(styles.size()) - 1);
        entry["preset"] = std::clamp(value.toInt(), 0, maxIdx);
    } else if (field == QStringLiteral("role")) {
        QString nextRole = value.toString();
        if (nextRole != QStringLiteral("follow") && nextRole != QStringLiteral("roam") &&
            nextRole != QStringLiteral("shelf"))
            return;
        entry["role"] = nextRole;
        if (nextRole == QStringLiteral("shelf") && entry.value("size", 42).toInt() > 100)
            entry["size"] = 100;
    } else {
        return;
    }
    if (list[index].toMap() == entry)
        return;
    list[index] = entry;
    options["extraCats"] = list;
    publish();
}
/** @brief Return a renderable style map for a preset index with global whiteOutline applied. */
QVariantMap Backend::styleForPreset(int index) const {
    if (styles.isEmpty())
        return options;
    int idx = std::clamp(index, 0, int(styles.size()) - 1);
    QVariantMap st = styles[idx].toMap();
    if (st.value("animal").toString() == QStringLiteral("picture"))
        st["animal"] = QStringLiteral("cat");
    st["whiteOutline"] = options.value("whiteOutline", false);
    return st;
}
/** @brief Keep pause temporary across launches. */
void Backend::toggle() {
    enabled = !enabled;
    emit changed();
}
/** @brief Trigger the selected character's call. */
void Backend::speak() { emit meow(); }
/** @brief Launch the interactive HD demo visualizer window detached. */
void Backend::launchDemo() {
    QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/catcursor-demo");
    if (!QFile::exists(exe))
        exe = QStandardPaths::findExecutable(QStringLiteral("catcursor-demo"));
    if (!exe.isEmpty())
        QProcess::startDetached(exe, {});
}
