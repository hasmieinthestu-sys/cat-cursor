#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "draw.h"
#include "rig.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class CatCursorTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    /** @brief Switching styles preserves desktop preferences. */
    void styleSelection() {
        Backend backend;
        QCOMPARE(backend.names().size(),18);
        backend.set("volume",45);
        backend.choose(6);
        QCOMPARE(backend.data().value("animal").toString(),"fox");
        QCOMPARE(backend.data().value("volume").toInt(),45);
        backend.saveStyle("  ");
        QCOMPARE(backend.names().size(),18);
        backend.saveStyle("Test");
        QCOMPARE(backend.names().last(),"Test");
        backend.choose(-1);
        QCOMPARE(backend.data().value("name").toString(),"Test");
    }

    /** @brief Every design should paint a visible animal both awake and asleep. */
    void renderStyles() {
        Backend backend;
        for (int i=0;i<backend.names().size();++i) {
            backend.choose(i);
            for (double t:{1.,9.}) {
                QImage image(120,120,QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                painter.translate(60,60);
                drawPet(painter,backend.data(),Motion{},t);
                painter.end();
                int pixels=0;
                for(int y=0;y<120;++y)
                    for(int x=0;x<120;++x)
                        pixels+=qAlpha(image.pixel(x,y))>0;
                QVERIFY2(pixels>200,qPrintable(backend.names()[i]));
            }
        }
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(item(window->contentItem(), "pause"));
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.active());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.active());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    /** @brief Every bundled PNG sprite loads cleanly with alpha and renders visible pixels. */
    void spritesLoadAndRenderCleanly() {
        const QStringList names{
            "pond_basin",        "pond_surface",       "koi_kohaku",        "koi_yamabuki",
            "koi_showa",         "koi_asagi",          "water_splash",      "water_ripple",
            "ball_yarn",         "ball_tennis",        "ball_jingle",       "movie_popcorn",
            "mini_keyboard",     "puff_cloud",         "prop_bush_tree",    "prop_cupboard",
            "prop_retro_tv",     "prop_cardboard_box", "prop_aim_reticle",  "prop_cactus_pot",
            "desk_pc_tower",     "desk_monitor_back",  "desk_mech_keyboard","desk_wireless_mouse",
            "desk_coffee_mug",   "desk_mini_succulent",
        };
        for (const QString &name : names) {
            QImage img(":/sprites/" + name + ".png");
            QVERIFY2(!img.isNull(), qPrintable("Missing sprite: " + name));
            QVERIFY2(img.hasAlphaChannel(), qPrintable("No alpha channel: " + name));
        }

        auto countAlpha = [](const QImage &im) {
            int n = 0;
            for (int y = 0; y < im.height(); ++y)
                for (int x = 0; x < im.width(); ++x)
                    n += qAlpha(im.pixel(x, y)) > 16;
            return n;
        };

        Motion m;
        m.ready = true;
        m.buddyReady = true;
        m.buddyAtDesk = true;
        m.buddyDesk = {160, 140};
        m.buddyPos = {160, 140};
        m.pond.persistent = true;
        m.pond.spawn({180, 140}, 1.0, 1.0);
        m.pond.addRipple(0, 0, 1.1, 32.0, true);

        QImage pondImg(360, 260, QImage::Format_ARGB32_Premultiplied);
        pondImg.fill(Qt::transparent);
        {
            QPainter p(&pondImg);
            drawKoiPond(p, m.pond, 1.0);
            drawKoiPondSplashes(p, m.pond, 1.0, false);
        }
        QImage pondImg2(360, 260, QImage::Format_ARGB32_Premultiplied);
        pondImg2.fill(Qt::transparent);
        {
            QPainter p(&pondImg2);
            drawKoiPond(p, m.pond, 1.6);
            drawKoiPondSplashes(p, m.pond, 1.6, false);
        }
        QVERIFY(countAlpha(pondImg) > 5000);
        QVERIFY(pondImg != pondImg2);

        for (int style : {0, 1, 2}) {
            QImage bImg(80, 80, QImage::Format_ARGB32_Premultiplied);
            bImg.fill(Qt::transparent);
            QPainter p(&bImg);
            drawToyBall(p, {40, 40}, {0, 0}, 0.0, 0.3, 0.1, style);
            QVERIFY(countAlpha(bImg) > 200);
        }

        for (int kind : {4, 5}) {
            StalkProp sp;
            sp.active = true;
            sp.kind = kind;
            sp.bornAt = 0.0;
            sp.scale = 1.0;
            sp.pos = {120, 140};
            sp.aimFrom = {20, 20};
            sp.aimTo = {120, 100};
            QImage pImg(240, 200, QImage::Format_ARGB32_Premultiplied);
            pImg.fill(Qt::transparent);
            QPainter p(&pImg);
            drawStalkProp(p, sp, 1.0);
            QVERIFY2(countAlpha(pImg) > 200, qPrintable(QString("Empty stalk prop kind=%1").arg(kind)));
        }

        for (int kind = 0; kind < 6; ++kind) {
            ShelfProp sp;
            sp.active = true;
            sp.kind = kind;
            sp.state = ShelfProp::State::resting;
            sp.bornAt = 0.0;
            sp.scale = 1.0;
            sp.pos = {60, 80};
            QImage pImg(120, 120, QImage::Format_ARGB32_Premultiplied);
            pImg.fill(Qt::transparent);
            QPainter p(&pImg);
            drawShelfProp(p, sp, 1.0);
            QVERIFY2(countAlpha(pImg) > 100, qPrintable(QString("Empty shelf prop kind=%1").arg(kind)));
        }

        QImage deskImg(300, 240, QImage::Format_ARGB32_Premultiplied);
        deskImg.fill(Qt::transparent);
        {
            QPainter p(&deskImg);
            drawBuddyDeskBack(p, m, 1.0, 1.2);
            drawBuddyDeskFront(p, m, 1.0, 1.2);
        }
        QVERIFY(countAlpha(deskImg) > 1000);

        QImage popImg(120, 120, QImage::Format_ARGB32_Premultiplied);
        popImg.fill(Qt::transparent);
        {
            QPainter p(&popImg);
            drawMoviePopcorn(p, {60, 95}, 1.0, 1.0, 1.0);
        }
        QVERIFY(countAlpha(popImg) > 300);

        // Verify top-shelf cat at shelfY=32, shelfSize=42 renders clearly with zero clipping at row y=0.
        resetCatTiming();
        Motion sm;
        QVariantMap sStyle = Backend().data();
        sStyle["shelfCats"] = true;
        sStyle["shelfCatCount"] = 1;
        sStyle["shelfY"] = 32.0;
        sStyle["shelfSize"] = 42.0;
        sStyle["movieMode"] = false;
        sm.move({960, 540}, 0.0);
        for (int i = 0; i < 20; ++i)
            stepShelf(sm, sStyle, i * 0.016, {1920, 1080});
        QVERIFY(sm.shelfCats[0].active);
        double sk = 42.0 / 64.0;
        QImage shelfImg(160, 100, QImage::Format_ARGB32_Premultiplied);
        shelfImg.fill(Qt::transparent);
        {
            QPainter p(&shelfImg);
            p.translate(80.0, 32.0 - 43.0 * .64 * sk);
            p.scale(sk, sk);
            renderShelfCat(p, sStyle, sm, 0, 0.32);
        }
        QVERIFY(countAlpha(shelfImg) > 250);
        int topRowClipped = 0;
        for (int x = 0; x < shelfImg.width(); ++x) {
            if (qAlpha(shelfImg.pixel(x, 0)) > 20)
                ++topRowClipped;
        }
        QCOMPARE(topRowClipped, 0);
    }

    /** @brief Extra cats CRUD enforces cap of 6, persists/strips cleanly, and renders resized floor cats & window props. */
    void extraCatsCrudAndRender() {
        Backend backend;
        backend.choose(4); // Siamese
        backend.addExtraCat(QStringLiteral("roam"));
        QCOMPARE(backend.data().value("extraCats").toList().at(0).toMap().value("preset").toInt(), 4);
        backend.choose(0);
        for (int i = 1; i < 8; ++i)
            backend.addExtraCat(i % 2 == 0 ? QStringLiteral("roam") : QStringLiteral("shelf"));
        QCOMPARE(backend.data().value("extraCats").toList().size(), 6);

        backend.updateExtraCat(0, QStringLiteral("size"), 200);
        QCOMPARE(backend.data().value("extraCats").toList().at(0).toMap().value("size").toInt(), 140);
        backend.updateExtraCat(1, QStringLiteral("size"), 200);
        QCOMPARE(backend.data().value("extraCats").toList().at(1).toMap().value("size").toInt(), 100);
        backend.updateExtraCat(0, QStringLiteral("role"), QStringLiteral("shelf"));
        QCOMPARE(backend.data().value("extraCats").toList().at(0).toMap().value("size").toInt(), 100);
        backend.updateExtraCat(0, QStringLiteral("role"), QStringLiteral("roam"));
        backend.updateExtraCat(0, QStringLiteral("preset"), 6);

        resetCatTiming();
        Motion m;
        m.move({500, 500}, 0.0);
        QVariantMap st = backend.data();
        stepExtraFloorCats(m, st, 0.0, {1920, 1080});
        QVERIFY(m.extraFloorCats[0].active);

        QImage ecImg(160, 160, QImage::Format_ARGB32_Premultiplied);
        ecImg.fill(Qt::transparent);
        {
            QPainter p(&ecImg);
            p.translate(80, 110);
            renderExtraFloorCat(p, backend.styleForPreset(m.extraFloorCats[0].presetIdx), m, 0, 0.1);
        }
        int ecPixels = 0;
        for (int y = 0; y < ecImg.height(); ++y)
            for (int x = 0; x < ecImg.width(); ++x)
                ecPixels += qAlpha(ecImg.pixel(x, y)) > 16;
        QVERIFY(ecPixels > 250);

        ShelfProp sp;
        sp.active = true;
        sp.kind = 0;
        sp.state = ShelfProp::State::resting;
        sp.bornAt = 0.0;
        sp.scale = 1.5;
        sp.pos = {80, 100};
        QImage propImg(160, 160, QImage::Format_ARGB32_Premultiplied);
        propImg.fill(Qt::transparent);
        {
            QPainter p(&propImg);
            drawShelfProp(p, sp, 1.0);
        }
        int pPixels = 0;
        for (int y = 0; y < propImg.height(); ++y)
            for (int x = 0; x < propImg.width(); ++x)
                pPixels += qAlpha(propImg.pixel(x, y)) > 16;
        QVERIFY(pPixels > 400);

        backend.removeExtraCat(0);
        QCOMPARE(backend.data().value("extraCats").toList().size(), 5);

        // QML regression check: ComboBox.activated(index) must not shadow Repeater delegate index.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend qmlBackend;
        qmlBackend.choose(4); // Siamese
        qmlBackend.addExtraCat(QStringLiteral("roam"));
        QCOMPARE(qmlBackend.data().value("extraCats").toList().at(0).toMap().value("preset").toInt(), 4);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &qmlBackend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QTRY_VERIFY(item(window->contentItem(), "extraCoat_0") != nullptr);
        QTRY_VERIFY(item(window->contentItem(), "extraRole_0") != nullptr);
        auto *coatBox = item(window->contentItem(), "extraCoat_0");
        QMetaObject::invokeMethod(coatBox, "activated", Q_ARG(int, 3)); // Calico
        QTRY_VERIFY(item(window->contentItem(), "extraRole_0") != nullptr);
        auto *roleBox = item(window->contentItem(), "extraRole_0");
        QMetaObject::invokeMethod(roleBox, "activated", Q_ARG(int, 2)); // Window edge
        const QVariantMap updated = qmlBackend.data().value("extraCats").toList().at(0).toMap();
        QCOMPARE(updated.value("preset").toInt(), 3);
        QCOMPARE(updated.value("role").toString(), QStringLiteral("shelf"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(CatCursorTests)
#include "catcursor_tests.moc"
