// BleLink.h - the Bluetooth Low Energy connection (how the bytes travel).
//
// Bluetooth is slow and asynchronous: looking for the module, connecting and asking what it offers each
// finish later, with a signal. So every step starts the next one from the signal of the one before.
//
//   scan -> connect -> discover services -> discover characteristics -> notifications on -> opened()
#pragma once
#include <QBluetoothDeviceDiscoveryAgent>
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QPointer>
#include <QTimer>

#include "Link.h"

class BleLink : public Link {
  Q_OBJECT
 public:
  explicit BleLink(QObject *parent = nullptr);
  void start() override;
  ~BleLink() override;
  void send(const QByteArray &bytes) override;
  void sendSecret(const QByteArray &bytes) override;  // the phone pairs with the module first, if it hasn't yet
  void upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) override;

 private:
  void scan();
  void connectTo(const QBluetoothDeviceInfo &info);
  void setupService();
  void write(const QLowEnergyCharacteristic &to, const QByteArray &bytes);
  void lost(const QString &why, int againMs);

  QBluetoothDeviceDiscoveryAgent agent_;
  QPointer<QLowEnergyController> ctl_;  // QPointer: becomes null by itself when the object is deleted
  QPointer<QLowEnergyService> svc_;
  QLowEnergyCharacteristic rx_, secret_;
  QTimer again_;
  bool open_ = false;
  bool scanning_ = false;
};
