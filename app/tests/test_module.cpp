// Module (what the pages use) with the pretend module behind it.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "DemoLink.h"
#include "History.h"
#include "Module.h"
#include "presets.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

// Lets Qt work until the condition is true, normally at most 4 s
template <class F>
static bool until(F ok, int ms = 4000) {
  QElapsedTimer t;
  t.start();
  while (!ok() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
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

    // the board: build something, undo all of it, and the module has what it had
    {
      load("Vinyl Pad");
      CHECK(until([&] { return m.active() == "Vinyl Pad" && m.rigReady() && !m.canUndo() && !m.cables().isEmpty(); }));
      const QVariantList was = m.cables(), nodes = m.nodes();
      m.cut(was[0].toMap()["id"].toString());
      CHECK(m.cables().size() == was.size() - 1 && m.canUndo());
      const QString keys = m.add("button");
      CHECK(!keys.isEmpty());
      said.clear();
      CHECK(!m.plug(keys, "va") && said.contains("needs notes"));
      CHECK(m.plug(keys, "j8"));
      for (int k = 0; k < 20; k++) m.slide("out1.attack_ms", k / 20.0);  // one step together
      int steps = 0;
      while (m.canUndo()) m.undo(), steps++;
      CHECK(steps == 4 && m.cables() == was && m.nodes() == nodes);
      t.restart();
      while (t.elapsed() < 700) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      m.readPatch();
      const int rev = m.rev();
      CHECK(until([&] { return m.rev() != rev; }) && m.cables() == was && m.nodes() == nodes);

      m.setPlaces({{"m1", QVariantList{0.5, 0.25}}});
      m.startTemplate("Empty");
      CHECK(until([&] { return m.cables().isEmpty() && m.canUndo(); }) && m.places().isEmpty());
      m.undo();
      CHECK(m.cables() == was && !m.canUndo());
      m.startTemplate("Two MIDI voices");
      CHECK(until([&] { return m.nodes().size() == 4 && m.cables().size() == 6; }));
      m.newPatch();
      CHECK(until([&] { return m.nodes().isEmpty() && m.rigReady() && !m.canUndo(); }));
      CHECK(Module::kinds(false).size() == 8 && Module::kinds(true).size() > 16 && Module::templates().size() == 8);
    }

    // the sequencer counts along between two answers: every step once, 250 ms each
    {
      m.run(true);
      CHECK(until([&] { return m.walk()[0].toInt() >= 0; }));
      std::vector<int> seen;
      auto c = QObject::connect(&m, &Module::walkChanged, [&] {
        const int s = m.walk()[0].toInt();
        if (seen.empty() || seen.back() != s) seen.push_back(s);
      });
      t.restart();
      while (t.elapsed() < 3000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
      QObject::disconnect(c);
      CHECK(seen.size() >= 11 && seen.size() <= 14);
      for (size_t k = 1; k < seen.size(); k++) CHECK(seen[k] == (seen[k - 1] + 1) % 16);
      CHECK(m.walk()[1].toInt() == -1);
    }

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

    // what a cable does, chosen on the page of the block
    {
      m.startTemplate("Sequencer voice");
      CHECK(until([&] { return m.rigReady() && m.canUndo(); }));
      CHECK(m.plug("g4", "q1"));
      QVariantMap run;
      for (const QVariant &v : m.ports("q1", false))
        if (v.toMap()["title"] == "From Gate 4") run = v.toMap();
      CHECK(run["value"] == "Run" && run["kind"] == "pick" && m.choices(run["id"].toString()).size() == 5);
      CHECK(m.choose(run["id"].toString(), 1) && m.ports("g4", false)[0].toMap()["value"] == "Reset");
      m.undo();
      CHECK(m.ports("g4", false)[0].toMap()["value"] == "Run");
    }

    // sounds: one from the card, one from the phone
    {
      m.readSounds();
      CHECK(until([&] { return m.choices("p1.file").size() == 9; }));
      CHECK(m.choose("p1.file", 1) && m.detail("sm")[0].toMap()["value"] == "kick");
      const QString file = QDir(dir.path()).filePath("Kick.wav");
      Sound s;
      s.rate = 48000;
      for (int i = 0; i < 48000; i++) s.mono.push_back(i < 9600 ? 0 : 0.2f * std::sin(i * 0.05f) * std::exp(-i / 20000.0f));
      const std::string wav = toCard(s);
      CHECK(wav.size() > 32000 && wav.size() < 32200);  // the 0.2 s of silence is gone, 0.8 s x 20 kHz x 2 bytes stay
      const Sound back = readWav(reinterpret_cast<const uint8_t *>(wav.data()), wav.size());
      CHECK(back.rate == 20000 && *std::max_element(back.mono.begin(), back.mono.end()) > 0.9f && std::fabs(back.mono.back()) < 0.001f);
      s.mono.assign(48000 * 9, 0.5f);
      CHECK(toCard(s).size() == 44 + 4 * 20000 * 2);  // normally at most 4 s
      s.mono.assign(100, 0);
      CHECK(toCard(s).empty() && toCard(Sound()).empty() && !readWav(nullptr, 0).rate);
      QFile f(file);
      CHECK(f.open(QIODevice::WriteOnly) && f.write(wav.data(), qint64(wav.size())) > 0);
      f.close();
      m.addSound(QUrl::fromLocalFile(file), -1);
      CHECK(m.sending() && until([&] { return !m.sending() && m.choices("p1.file").size() == 10; }));
      CHECK(m.detail("sm")[1].toMap()["value"] == "Kick 2");  // the card sees no capitals, so not over "kick"
      said.clear();
      m.addSound(QUrl::fromLocalFile(QCoreApplication::applicationFilePath()), 3);
      CHECK(until([&] { return said.contains("can't read"); }) && !m.sending());
      m.playSound(0);
    }

    // the log on the phone
    {
      const QString db = QDir(dir.path()).filePath("h.sqlite");
      int had = 0;
      {
        History h(&m, db);
        CHECK(h.series(0, 100).isEmpty());
        emit m.linkChanged();
        CHECK(until([&] { return h.minutes() > 0; }) && h.busy() && h.part() < 0.2);
        CHECK(until([&] { return !h.busy(); }, 20000) && h.minutes() >= 5 * 1440 - 1 && h.minutes() <= 5 * 1440 + 2);
        had = h.minutes();
        const QVariantMap day = h.series(86400, 240), all = h.series(0, 240);
        CHECK(day["temp"].toMap()["v"].toList().size() == 240 && day["to"].toLongLong() - day["from"].toLongLong() == 86400);
        CHECK(day["temp"].toMap()["lo"].toDouble() > 19 && day["temp"].toMap()["hi"].toDouble() < 24);
        int holes = 0;
        for (const QVariant &v : all["drift1"].toMap()["v"].toList()) holes += v.isNull();
        CHECK(holes >= 2 && holes <= 4);  // the 90 minutes that someone played: no drift, but there is a temperature
        for (const QVariant &v : all["temp"].toMap()["v"].toList()) CHECK(!v.isNull());
        qint64 next = 0;
        bool more = false;
        CHECK(!h.store("60,1,2,3,4,5,6\n120,1,2", next, more) && h.minutes() == had);  // cut off: nothing of it
      }
      History h(&m, db);  // the next start: everything is still there
      CHECK(h.minutes() == had && !h.series(3600, 240).isEmpty());
      CHECK(h.series(3600, 240)["rh"].toMap()["v"].toList().size() == 60);
    }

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
