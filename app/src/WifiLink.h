// WifiLink.h - the module over the WiFi network that the phone is on too. The same questions as over Bluetooth
// ("7 GET /api/status"), but each one goes as an ordinary web request, like the web page does it.
//
// Finding it: the address of last time, the name synthpatch.local and our own mDNS question (mdns.h) are tried
// at the same moment. The first address where a module answers wins.
#pragma once
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStringList>
#include <QTimer>
#include <QUdpSocket>

#include "Link.h"
#include "bleproto.h"

class WifiLink : public Link {
  Q_OBJECT
 public:
  // `address` = "" to look for it, or "192.168.1.20" (with ":8080" behind it if you like)
  explicit WifiLink(const QString &address, QObject *parent = nullptr);
  void start() override;
  void send(const QByteArray &bytes) override;
  void upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) override;
  bool needsCode() const override { return false; }  // the web page has no code either

 signals:
  void found(const QString &address);  // remember it for the next time

 private:
  void knock(const QString &address);  // is there a module at this address?
  void lost(const QString &why);
  QNetworkReply *request(const QString &address, const bleproto::Request &r, int timeoutMs);

  const QString typed_;
  QString here_;                 // the module, "" = not found yet
  QNetworkAccessManager net_;
  QUdpSocket mdns_;
  QTimer again_, giveUp_;
  QStringList knocked_;          // in this round
  bleproto::LineReader reader_;
  int misses_ = 0;               // questions without an answer, after each other
};
