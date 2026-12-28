// Link.h - "something that carries bytes to a module and back". Module (Module.h) only knows this
// class, so it doesn't care whether it talks to the real module (BleLink) or a pretend one (DemoLink).
//
// C++ lesson: an ABSTRACT CLASS. The functions with "= 0" have no code here; each child class must
// write them.
#pragma once
#include <QObject>

class Link : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  virtual void start() = 0;                       // look for the module and connect
  virtual void send(const QByteArray &bytes) = 0;

 signals:
  void opened();                     // connected: you can send now
  void closed();
  void received(const QByteArray &bytes);
  void status(const QString &text);  // a short text for the user
};
