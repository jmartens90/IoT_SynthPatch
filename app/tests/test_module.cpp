// Module (what the pages use) with the pretend module behind it.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdio>

#include "DemoLink.h"
#include "Module.h"
#include "presets.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

// Lets Qt work until the condition is true, at most 4 s
template <class F>
static bool until(F ok) {
  QElapsedTimer t;
  t.start();
  while (!ok() && t.elapsed() < 4000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  return ok();
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;  // so that the test doesn't touch the code the real app remembers
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
  app.setOrganizationName("test"), app.setApplicationName("test");
  {
    DemoLink link;
    Module m(&link);
    QString said;
    QObject::connect(&m, &Module::message, [&](const QString &t) { said = t; });
    link.start();
    CHECK(until([&] { return m.needCode(); }));
    m.enterCode("111111");
    CHECK(until([&] { return !said.isEmpty(); }) && !m.ready());
    m.enterCode("123456");
    CHECK(until([&] { return m.ready() && m.patches().size() == 3 + presets::COUNT && m.rigReady() && !m.live().isEmpty(); }));
    CHECK(m.active() == "Vinyl Pad");

    auto running = [&] { return m.live()["seq"].toMap()["running"].toBool(); };
    CHECK(running());
    m.run(false);
    CHECK(until([&] { return !running(); }));
    auto mode = [&](int i) { return m.live()["ch"].toList()[i].toMap()["mode"].toString(); };
    m.keepInTune(1);
    CHECK(until([&] { return mode(1) == "hold"; }));
    m.letDrift(0);
    CHECK(until([&] { return mode(0) == "free"; }));
    // build something, save it, and find it back after another patch
    auto value = [&](const char *id) {
      for (const QVariant &t : m.detail("j7"))
        if (t.toMap()["id"] == id) return t.toMap()["value"].toString();
      return QString();
    };
    CHECK(!m.modified() && m.choose("j7.mode", 3) && m.modified() && value("j7.mode") == "Envelope");
    for (int i = 0; i <= 50; i++) m.slide("out7.attack_ms", i / 50.0);  // a finger on the slider
    m.slide("out7.attack_ms", 0.5);
    CHECK(value("out7.attack_ms") == "100 ms");
    m.savePatch("  ");
    CHECK(said.contains("name"));
    m.savePatch("Test 7");
    CHECK(until([&] { return m.active() == "Test 7"; }) && !m.modified() && m.isSaved("test 7") && !m.isSaved("Test 8"));
    m.newPatch();
    CHECK(until([&] { return m.modified() && m.active().isEmpty() && value("j7.mode") == "Nothing"; }));
    m.choose("j7.mode", 4);  // while the module still sends the patch before: the newest tap wins
    m.readPatch();
    m.choose("j7.mode", 7);
    CHECK(until([&] { return !m.live().isEmpty(); }));
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 600) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(value("j7.mode") == "Fixed V");
    auto load = [&](const char *name) {
      for (const QVariant &p : m.patches())
        if (p.toMap()["name"] == name) return m.loadPatch(p.toMap());
    };
    load("Test 7");
    CHECK(until([&] { return m.active() == "Test 7" && value("out7.attack_ms") == "100 ms"; }));
    load("Slow strings");  // a saved one, with a space in the name
    CHECK(until([&] { return m.active() == "Slow strings"; }));
    load("Round Bass");  // a built-in one
    CHECK(until([&] { return m.active() == "Round Bass"; }));

    // the patch bay: put one in, go to the next, and a rule of its own
    CHECK(until([&] { return m.bay().size() == 3; }));
    m.bayPut(3, QVariantMap{{"name", "Flute Lead"}, {"preset", 1}});
    CHECK(until([&] { return m.bay().size() == 4 && m.bay()[3].toMap()["preset"].toBool(); }));
    m.bayRemove(1);
    CHECK(until([&] { return m.bay().size() == 3; }));
    m.bayLoad(0);
    CHECK(until([&] { return m.active() == "My bass"; }));
    m.bayStep(1);
    CHECK(until([&] { return m.active() == "Key Runner"; }));
    const bool before = m.modified();
    m.choose("r1.addpatch", 1002);
    CHECK(m.modified() == before && m.grid("patchrules").size() == 2);
    m.readBay();  // it comes back from the module
    CHECK(until([&] { return m.grid("patchrules")[0].toMap()["title"] == "Gate 3 goes on"; }));

    // the notes of a sequencer go there and back
    t.restart();
    while (t.elapsed() < 700) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    m.setStep(0, 2, 5, 61, 14);
    m.setStep(0, 2, 6, 61, 15);
    m.savePatch("Steps");
    CHECK(until([&] { return m.active() == "Steps"; }));
    load("Round Bass");
    CHECK(until([&] { return m.active() == "Round Bass" && m.bankEmpty(0, 2); }));
    load("Steps");
    CHECK(until([&] { return m.active() == "Steps" && m.steps(0, 2)[5].toMap()["name"] == "C#4" && m.steps(0, 2)[6].toMap()["tied"].toBool(); }));
    m.playBank(0, 2);
    CHECK(until([&] { return m.live()["seq"].toMap()["bank"].toInt() == 3; }));

    // a tuning tool
    m.openTool(1);
    CHECK(until([&] { return m.tool()["title"] == "VCO calibration" && m.tool()["lines"].toList().size() == 11; }));
    m.useTool("Input", 1);
    CHECK(until([&] { return m.tool()["lines"].toList()[0].toList()[1] == "R"; }));
    m.closeTool();
    CHECK(m.tool().isEmpty());

    // a network for the module
    CHECK(m.wifi()["ssid"] == "Home");
    m.scanWifi();
    CHECK(until([&] { return m.wifi()["nets"].toList().size() == 4 && !m.wifi()["busy"].toBool(); }));  // Home was there twice
    CHECK(m.wifi()["nets"].toList()[0].toMap()["sub"] == "connected");
    said.clear();
    m.addWifi("Studio", "short");
    CHECK(said.contains("8 to 63"));
    bool added = false;
    QObject::connect(&m, &Module::wifiAdded, [&] { added = true; });
    m.addWifi(QString::fromUtf8("Caf\u00e9 & co"), "a+b&c d%");
    CHECK(until([&] { return added; }));
    m.askWifi();
    CHECK(until([&] { return m.wifi()["ssid"] == QString::fromUtf8("Caf\u00e9 & co"); }));

    emit link.closed();
    CHECK(!m.ready());
  }
  {  // the next time it knows the code
    DemoLink link;
    Module m(&link);
    link.start();
    CHECK(until([&] { return m.ready(); }) && !m.needCode());
  }
  CHECK(Module::noteName(261.63) == "C4" && Module::noteName(27.5) == "A0" && Module::noteName(0) == "-");
  std::printf("module: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
