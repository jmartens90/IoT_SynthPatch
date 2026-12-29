// The app: the module on your phone, over Bluetooth or over the WiFi network of your home.
// C++ does the connection and the questions (Connection, Module), QML draws the pages (qml/*.qml).
#include <QDir>
#include <QStandardPaths>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStyleHints>
#include <QSettings>

#include "brand.h"
#include "BleLink.h"
#include "Connection.h"
#include "DemoLink.h"
#include "History.h"
#include "Module.h"
#include "Phone.h"
#include "WifiLink.h"
#include "decode.h"
#include "logo_svg.h"

int main(int argc, char *argv[]) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationName("SynthPatch");  // the folder of its settings, not what you see: brand.h
  QGuiApplication::setOrganizationName("SynthPatch");  // QSettings needs both names
  QQuickStyle::setStyle("Basic");

  QCommandLineParser args;
  args.addOption({"demo", "a pretend module (code 123456)"});
  args.addOption({"page", "start on page 0..5 (patches, patch bay, build, sequencer, tune, history)", "n", "0"});
  args.addOption({"dark", "dark colours, whatever the phone uses"});
  args.addOption({"size", "size of the window on a PC, to try a small phone", "w x h", "400x800"});
  args.process(app);
  const bool demo = args.isSet("demo");
  if (demo) QGuiApplication::setApplicationName("SynthPatch demo");  // its own remembered code

  Connection connection([demo](const QString &way, const QString &address) -> Link * {
    const bool wifi = way == "wifi";
    if (demo) return new DemoLink(nullptr, !wifi);
    if (!wifi) return new BleLink;
    auto *link = new WifiLink(address);
    QObject::connect(link, &WifiLink::found, [](const QString &at) { QSettings().setValue("address", at); });
    return link;
  });
  Module module(&connection);
  module.setDecoder(decodeSound);
  const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(folder);
  History history(&module, folder + "/history.sqlite");

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  const bool phoneDark = app.styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
  const bool phoneDark = app.palette().color(QPalette::Window).lightness() < 128;
#endif
  const bool dark = args.isSet("dark") || phoneDark;
  const QStringList size = args.value("size").split('x');

  Phone phone;
  QQmlApplicationEngine engine;
  engine.rootContext()->setContextProperty("phone", &phone);
  engine.rootContext()->setContextProperty("synth", &module);
  engine.rootContext()->setContextProperty("logbook", &history);
  engine.rootContext()->setContextProperty("brandName", BRAND_NAME);
  engine.rootContext()->setContextProperty("connection", &connection);
  engine.rootContext()->setContextProperty("logoPath", LOGO_PATH);  // the drawings of logo.h
  engine.rootContext()->setContextProperty("namePath", NAME_PATH);
  engine.rootContext()->setContextProperty("nameWidth", QString(NAME_W).toInt());
  engine.setInitialProperties({{"dark", dark}, {"page", args.value("page").toInt()},
                               {"width", size.value(0).toInt()}, {"height", size.value(1).toInt()}});
  QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                   [](QObject *o, const QUrl &) { if (!o) QCoreApplication::exit(1); }, Qt::QueuedConnection);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  engine.loadFromModule("SynthPatch", "Main");
#else
  engine.load(QUrl(QStringLiteral("qrc:/SynthPatch/qml/Main.qml")));
#endif
  if (!engine.rootObjects().isEmpty())
    if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) phone.watch(w);
  connection.start();
  return app.exec();
}
