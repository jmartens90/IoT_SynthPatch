// Link.h - "something that carries bytes to a module and back". Module (Module.h) only knows this
// class, so it doesn't care whether it talks over Bluetooth (BleLink), over WiFi (WifiLink) or to a
// pretend module (DemoLink).
//
// C++ lesson: an ABSTRACT CLASS. The functions with "= 0" have no code here; each child class must
// write them.
#pragma once
#include <QObject>
#include <functional>

class Link : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  virtual void start() = 0;                       // look for the module and connect
  virtual void send(const QByteArray &bytes) = 0;
  virtual void sendSecret(const QByteArray &bytes) { send(bytes); }  // with a password in it
  // A sound to the SD card. address = where the module is on the WiFi, for a link that doesn't know that itself
  using Uploaded = std::function<void(int status, const QByteArray &body)>;  // status 0 = could not reach it
  virtual void upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) = 0;
  virtual bool needsCode() const { return true; }  // does the module ask for the code on its screen?

 signals:
  void opened();                     // connected: you can send now
  void closed();
  void received(const QByteArray &bytes);
  void status(const QString &text);  // a short text for the user
};
