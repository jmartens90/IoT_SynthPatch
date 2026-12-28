#include "Connection.h"

#include <QSettings>

Connection::Connection(Maker make, QObject *parent) : Link(parent), make_(std::move(make)) {
  const QSettings s;
  way_ = s.value("way").toString();
  address_ = s.value("typed").toString();
  // Up to version 2.3 there was only Bluetooth: someone who has a code from then goes on with that
  if (way_.isEmpty() && s.contains("code")) way_ = "bluetooth";
}

void Connection::use(const QString &way, const QString &address) {
  way_ = way;
  address_ = address.trimmed();
  QSettings s;
  s.setValue("way", way_);
  s.setValue("typed", address_);
  start();
  emit changed();
}

void Connection::start() {
  if (link_) {
    link_->disconnect(this);  // nothing more from the old one
    link_->deleteLater();
    link_.clear();
  }
  if (open_) {
    open_ = false;
    emit closed();
  }
  if (way_.isEmpty()) return;
  link_ = make_(way_, address_);
  link_->setParent(this);
  connect(link_, &Link::opened, this, [this] { open_ = true; emit opened(); });
  connect(link_, &Link::closed, this, [this] { open_ = false; emit closed(); });
  connect(link_, &Link::received, this, &Link::received);
  connect(link_, &Link::status, this, &Link::status);
  link_->start();
}

void Connection::send(const QByteArray &bytes) {
  if (link_) link_->send(bytes);
}

void Connection::sendSecret(const QByteArray &bytes) {
  if (link_) link_->sendSecret(bytes);
}

void Connection::upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) {
  if (link_) link_->upload(address, name, wav, std::move(done));
}
