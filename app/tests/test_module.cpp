// Module (what the pages use) with the pretend module behind it.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdio>

#include "DemoLink.h"
#include "Module.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

// Lets Qt work until the condition is true, at most 5 s
template <class F>
static bool until(F ok) {
  QElapsedTimer t;
  t.start();
  while (!ok() && t.elapsed() < 5000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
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
    CHECK(until([&] { return m.ready() && m.patches().size() == 11 && !m.live().isEmpty(); }));
    CHECK(m.active() == "Vinyl Pad");

    auto running = [&] { return m.live()["seq"].toMap()["running"].toBool(); };
    CHECK(running());
    m.run(false);
    CHECK(until([&] { return !running(); }));
    m.mute(8);
    CHECK(until([&] { return m.live()["mutes"].toInt() == 0x80; }));
    auto mode = [&](int i) { return m.live()["ch"].toList()[i].toMap()["mode"].toString(); };
    m.keepInTune(1);
    CHECK(until([&] { return mode(1) == "hold"; }));
    m.letDrift(0);
    CHECK(until([&] { return mode(0) == "free"; }));
    m.loadPatch(m.patches()[2].toMap());  // a saved one, with a space in the name
    CHECK(until([&] { return m.active() == "Slow strings"; }));
    m.loadPatch(m.patches()[3].toMap());  // the first built-in one
    CHECK(until([&] { return m.active() == "Round Bass"; }));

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
