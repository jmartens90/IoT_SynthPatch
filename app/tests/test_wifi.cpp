// The way over WiFi: WifiLink against a small web server on this PC that plays the module, and changing over
// from one way to the other (Connection).
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <cstdio>

#include "Connection.h"
#include "DemoLink.h"
#include "Module.h"
#include "WifiLink.h"
#include "upload.h"

static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

template <class F>
static bool until(F ok, int ms = 5000) {
  QElapsedTimer t;
  t.start();
  while (!ok() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  return ok();
}

// Takes web requests and lets DemoLink answer them
class Server : public QTcpServer {
 public:
  bool isModule = true;
  QList<QByteArray> asked;
  QByteArray file;  // the last upload
  Server() : demo_(nullptr, false) {
    connect(this, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *s = nextPendingConnection()) {
        connect(s, &QTcpSocket::readyRead, this, [this, s] {
          const QByteArray head = s->peek(8000);
          if (!head.contains("\r\n\r\n")) return;
          if (head.startsWith("POST /api/samples/upload")) {  // wait for all of it
            const qint64 size = head.mid(head.toLower().indexOf("content-length:") + 15).split('\r')[0].trimmed().toLongLong();
            if (s->bytesAvailable() < head.indexOf("\r\n\r\n") + 4 + size) return;
            file = s->readAll();
            asked << file.split('\r')[0];
            return reply(s, 200, "ok");
          }
          const QList<QByteArray> first = s->readAll().split('\r').first().split(' ');
          asked << first[0] + ' ' + first[1];
          if (!isModule) return reply(s, 200, "<html>a printer</html>");
          waiting_ << s;
          // a password over WiFi goes the same way as everything else, so ask DemoLink the way that allows it
          const QByteArray line = "1 " + asked.last() + '\n';
          if (first[1].startsWith("/api/wifi/add")) demo_.sendSecret(line);
          else demo_.send(line);
        });
      }
    });
    connect(&demo_, &Link::received, this, [this](const QByteArray &b) {
      for (const Answer &a : reader_.feed(b.constData(), size_t(b.size())))
        if (!waiting_.isEmpty()) {
          if (QTcpSocket *s = waiting_.takeFirst()) reply(s, a.status, QByteArray::fromStdString(a.body));
        }
    });
  }

 private:
  static void reply(QTcpSocket *s, int status, const QByteArray &body) {
    s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    s->disconnectFromHost();
  }
  DemoLink demo_;
  AnswerReader reader_;
  QList<QPointer<QTcpSocket>> waiting_;
};

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
  app.setOrganizationName("test"), app.setApplicationName("test");

  Server server;
  CHECK(server.listen(QHostAddress::LocalHost));
  const quint16 port = server.serverPort();
  const QString here = "127.0.0.1:" + QString::number(port);
  auto make = [](const QString &way, const QString &address) -> Link * {
    if (way == "wifi") return new WifiLink(address);
    return new DemoLink;
  };
  {
    Connection c(make);
    Module m(&c);
    QString said;
    QObject::connect(&m, &Module::message, [&](const QString &t) { said = t; });
    CHECK(c.way().isEmpty());  // the first time the app asks which way
    c.start();
    CHECK(!until([&] { return m.ready() || m.needCode(); }, 300));

    c.use("wifi", ' ' + here + ' ');
    CHECK(until([&] { return m.ready() && m.rigReady() && !m.live().isEmpty() && !m.patches().isEmpty(); }) && !m.needCode());
    CHECK(m.active() == "Vinyl Pad");
    m.run(false);
    CHECK(until([&] { return server.asked.contains("POST /api/run?on=0"); }));
    bool added = false;
    QObject::connect(&m, &Module::wifiAdded, [&] { added = true; });
    m.addWifi("My net", "pass & word");
    CHECK(until([&] { return added; }) && server.asked.contains("POST /api/wifi/add?ssid=My%20net&pass=pass%20%26%20word"));

    int answer = -1;
    c.upload("", "a sound", "RIFF" + QByteArray(150000, 'x'), [&](int status, const QByteArray &) { answer = status; });
    CHECK(until([&] { return answer == 200; }) && server.asked.last().startsWith("POST /api/samples/upload?name=a%20sound "));
    CHECK(server.file.contains("name=\"file\"; filename=\"s.wav\"") && server.file.contains("\r\n\r\nRIFFxxx") && server.file.size() > 150000);
    uploadSound(&c, "127.0.0.1:1", "x", "RIFF", [&](int status, const QByteArray &) { answer = status; });
    CHECK(until([&] { return answer == 0; }));

    server.close();  // the module is switched off
    CHECK(until([&] { return !m.ready(); }, 9000));
    CHECK(server.listen(QHostAddress::LocalHost, port));
    CHECK(until([&] { return m.ready(); }, 9000));  // and on again

    c.use("bluetooth");
    CHECK(until([&] { return m.needCode(); }) && !m.ready());
    m.enterCode("123456");
    CHECK(until([&] { return m.ready(); }));
    CHECK(QSettings().value("address") == "192.168.1.20");  // learned from the module
    c.use("wifi", here);
    CHECK(until([&] { return m.ready(); }));
    CHECK(QSettings().value("code") == "123456");  // still known for the next time
  }
  {  // the next time: the same way at once. And something else at that address isn't a module
    Connection c(make);
    CHECK(c.way() == "wifi" && c.address() == here);
    server.isModule = false;
    server.asked.clear();
    Module m(&c);
    c.start();
    CHECK(until([&] { return !server.asked.isEmpty(); }) && !until([&] { return m.ready(); }, 500));
  }
  std::printf("wifi: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
