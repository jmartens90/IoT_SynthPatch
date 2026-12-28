#include "WifiLink.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QSettings>
#include <QUrl>

#include "mdns.h"
#include "upload.h"

static const char *const HOST = "synthpatch";

WifiLink::WifiLink(const QString &address, QObject *parent) : Link(parent), typed_(address.trimmed()) {
  net_.setProxy(QNetworkProxy::NoProxy);  // the module is on our own network
  again_.setSingleShot(true);
  connect(&again_, &QTimer::timeout, this, &WifiLink::start);
  giveUp_.setSingleShot(true);
  connect(&giveUp_, &QTimer::timeout, this, [this] {
    lost(typed_.isEmpty() ? tr("Not found. Are the phone and the module on the same WiFi?") : tr("Nothing answers at %1").arg(typed_));
  });
  connect(&mdns_, &QUdpSocket::readyRead, this, [this] {
    while (mdns_.hasPendingDatagrams()) {
      const QByteArray d = mdns_.receiveDatagram().data();
      const std::string ip = mdns::address(d.constData(), size_t(d.size()), HOST);
      if (!ip.empty()) knock(QString::fromStdString(ip));
    }
  });
}

void WifiLink::start() {
  emit status(tr("Looking for the module"));
  here_.clear();
  knocked_.clear();
  misses_ = 0;
  giveUp_.start(6000);
  if (!typed_.isEmpty()) return knock(typed_);
  const QString known = QSettings().value("address").toString();
  if (!known.isEmpty()) knock(known);
  knock(QString(HOST) + ".local");
  if (mdns_.state() != QAbstractSocket::BoundState) mdns_.bind(QHostAddress::AnyIPv4, 0);
  const std::string q = mdns::question(HOST);
  mdns_.writeDatagram(q.data(), qint64(q.size()), QHostAddress("224.0.0.251"), 5353);
}

QNetworkReply *WifiLink::request(const QString &address, const bleproto::Request &r, int timeoutMs) {
  QNetworkRequest q(QUrl::fromEncoded("http://" + address.toUtf8() + QByteArray::fromStdString(r.target)));
  q.setTransferTimeout(timeoutMs);
  q.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
  return r.verb == "GET" ? net_.get(q) : net_.post(q, QByteArray());
}

void WifiLink::knock(const QString &address) {
  if (!here_.isEmpty() || knocked_.contains(address)) return;
  knocked_ << address;
  bleproto::Request r;
  r.verb = "GET", r.target = "/api/status";
  QNetworkReply *a = request(address, r, 5000);
  connect(a, &QNetworkReply::finished, this, [this, a, address] {
    a->deleteLater();
    // Another device can have this address by now, so look if it really is our module
    const QString fw = QJsonDocument::fromJson(a->readAll()).object()["fw"].toString();
    if (!here_.isEmpty() || !giveUp_.isActive() || !fw.startsWith("driftlog")) return;
    here_ = address;
    giveUp_.stop();
    if (address != QString(HOST) + ".local") emit found(address);
    emit opened();
  });
}

void WifiLink::send(const QByteArray &bytes) {
  for (const std::string &line : reader_.feed(bytes.constData(), size_t(bytes.size()))) {
    bleproto::Request r;
    if (here_.isEmpty() || !bleproto::parse(line, r)) continue;
    QNetworkReply *a = request(here_, r, 9000);
    connect(a, &QNetworkReply::finished, this, [this, a, id = r.id] {
      a->deleteLater();
      if (here_.isEmpty()) return;  // the answer of a connection that is gone
      const int code = a->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      const QByteArray body = a->readAll();
      misses_ = code ? 0 : misses_ + 1;
      if (misses_ >= 3) return lost(tr("Connection lost, trying again"));
      emit received(QByteArray::fromStdString(bleproto::answerHead(id, code ? code : 502, size_t(body.size()))) + body);
    });
  }
}

void WifiLink::lost(const QString &why) {
  giveUp_.stop();
  const bool was = !here_.isEmpty();
  here_.clear();
  if (was) emit closed();
  emit status(why);
  again_.start(3000);
}

void WifiLink::upload(const QString &, const QString &name, const QByteArray &wav, Uploaded done) {
  uploadSound(this, here_, name, wav, std::move(done));
}
