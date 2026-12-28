// SynthPatch app: the module on your phone, over Bluetooth.
// C++ does the Bluetooth and the questions (Link, Module), QML draws the pages (qml/*.qml).
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStyleHints>
#include <memory>

#include "brand.h"
#include "BleLink.h"
#include "DemoLink.h"
#include "Module.h"

int main(int argc, char *argv[]) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationName("SynthPatch");  // the folder of its settings, not what you see: brand.h
  QGuiApplication::setOrganizationName("SynthPatch");  // QSettings needs both names
  QQuickStyle::setStyle("Basic");

  QCommandLineParser args;
  args.addOption({"demo", "a pretend module instead of Bluetooth (code 123456)"});
  args.addOption({"page", "start on page 0..4 (patches, patch bay, build, sequencer, tune)", "n", "0"});
  args.addOption({"dark", "dark colours, whatever the phone uses"});
  args.addOption({"size", "size of the window on a PC, to try a small phone", "w x h", "400x800"});
  args.process(app);
  const bool demo = args.isSet("demo");
  if (demo) QGuiApplication::setApplicationName("SynthPatch demo");  // its own remembered code

  std::unique_ptr<Link> link;
  if (demo) link = std::make_unique<DemoLink>();
  else link = std::make_unique<BleLink>();
  Module module(link.get());

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  const bool phoneDark = app.styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
  const bool phoneDark = app.palette().color(QPalette::Window).lightness() < 128;
#endif
  const bool dark = args.isSet("dark") || phoneDark;
  const QStringList size = args.value("size").split('x');

  QQmlApplicationEngine engine;
  engine.rootContext()->setContextProperty("synth", &module);
  engine.rootContext()->setContextProperty("brandName", BRAND_NAME);
  engine.rootContext()->setContextProperty("brandFirst", BRAND_FIRST);
  engine.rootContext()->setContextProperty("brandRest", BRAND_REST);
  engine.setInitialProperties({{"dark", dark}, {"page", args.value("page").toInt()},
                               {"width", size.value(0).toInt()}, {"height", size.value(1).toInt()}});
  QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                   [](QObject *o, const QUrl &) { if (!o) QCoreApplication::exit(1); }, Qt::QueuedConnection);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  engine.loadFromModule("SynthPatch", "Main");
#else
  engine.load(QUrl(QStringLiteral("qrc:/SynthPatch/qml/Main.qml")));
#endif
  link->start();
  return app.exec();
}
