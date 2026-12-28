// Connection.h - which way to the module: Bluetooth or WiFi. For Module this is just a Link; it passes everything
// on to the BleLink or WifiLink of the moment. The pages see it as "connection" and can switch it.
#pragma once
#include <QPointer>
#include <functional>

#include "Link.h"

class Connection : public Link {
  Q_OBJECT
  Q_PROPERTY(QString way READ way NOTIFY changed)          // "bluetooth", "wifi", or "" = not chosen yet
  Q_PROPERTY(QString address READ address NOTIFY changed)  // typed by hand, "" = the app looks for it

 public:
  // Makes the link for a way. main.cpp gives the real ones, --demo and the tests a pretend one
  using Maker = std::function<Link *(const QString &way, const QString &address)>;
  explicit Connection(Maker make, QObject *parent = nullptr);

  QString way() const { return way_; }
  QString address() const { return address_; }
  Q_INVOKABLE void use(const QString &way, const QString &address = QString());  // and remember it

  void start() override;
  void send(const QByteArray &bytes) override;
  void sendSecret(const QByteArray &bytes) override;
  void upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) override;
  bool needsCode() const override { return link_ && link_->needsCode(); }

 signals:
  void changed();

 private:
  Maker make_;
  QPointer<Link> link_;
  QString way_, address_;
  bool open_ = false;
};
