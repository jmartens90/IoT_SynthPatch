#include "BleLink.h"
#include "upload.h"

#include <QCoreApplication>
#include <QLowEnergyDescriptor>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#endif

// The same as in firmware/driftlog/src/blelink.cpp
static const QBluetoothUuid SERVICE(QStringLiteral("6e5a0001-5b1d-4c2a-9e43-53594e544850"));
static const QBluetoothUuid RX(QStringLiteral("6e5a0002-5b1d-4c2a-9e43-53594e544850"));  // app -> module
static const QBluetoothUuid TX(QStringLiteral("6e5a0003-5b1d-4c2a-9e43-53594e544850"));  // module -> app
static const QBluetoothUuid SECRET(QStringLiteral("6e5a0004-5b1d-4c2a-9e43-53594e544850"));  // app -> module, encrypted

BleLink::BleLink(QObject *parent) : Link(parent) {
  agent_.setLowEnergyDiscoveryTimeout(10000);
  connect(&agent_, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered, this, [this](const QBluetoothDeviceInfo &d) {
    if (!scanning_ || !(d.serviceUuids().contains(SERVICE) || d.name() == QLatin1String("SynthPatch"))) return;
    scanning_ = false;
    agent_.stop();
    connectTo(d);
  });
  connect(&agent_, &QBluetoothDeviceDiscoveryAgent::finished, this, [this] {
    if (!scanning_) return;
    emit status(tr("Not found. Is Bluetooth on in the module? (Menu > System > Bluetooth)"));
    again_.start(1000);
  });
  connect(&agent_, &QBluetoothDeviceDiscoveryAgent::errorOccurred, this, [this] {
    scanning_ = false;
    emit status(agent_.errorString());
    again_.start(4000);
  });
  again_.setSingleShot(true);
  connect(&again_, &QTimer::timeout, this, &BleLink::scan);
}

BleLink::~BleLink() {
  scanning_ = false;
  agent_.disconnect(this);
  agent_.stop();
  if (!ctl_) return;
  ctl_->disconnect(this);
  ctl_->disconnectFromDevice();  // so that the module is free for the next one
}

void BleLink::start() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  // Android asks once: "allow this app to find nearby devices?"
  QBluetoothPermission p;
  p.setCommunicationModes(QBluetoothPermission::Access);
  switch (qApp->checkPermission(p)) {
    case Qt::PermissionStatus::Undetermined:
      qApp->requestPermission(p, this, [this](const QPermission &) { start(); });
      return;
    case Qt::PermissionStatus::Denied:
      emit status(tr("Allow Nearby devices for this app in the settings of the phone"));
      return;
    case Qt::PermissionStatus::Granted:
      break;
  }
#endif
  scan();
}

void BleLink::scan() {
  scanning_ = true;
  emit status(tr("Looking for the module"));
  agent_.start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
}

void BleLink::connectTo(const QBluetoothDeviceInfo &info) {
  emit status(tr("Connecting"));
  if (ctl_) {
    ctl_->disconnect(this);  // no late signals from the old connection
    ctl_->deleteLater();
  }
  ctl_ = QLowEnergyController::createCentral(info, this);
  connect(ctl_, &QLowEnergyController::connected, ctl_, &QLowEnergyController::discoverServices);
  connect(ctl_, &QLowEnergyController::discoveryFinished, this, &BleLink::setupService);
  connect(ctl_, &QLowEnergyController::disconnected, this, [this] { lost(tr("Connection lost, trying again"), 2000); });
  connect(ctl_, &QLowEnergyController::errorOccurred, this, [this] { lost(ctl_ ? ctl_->errorString() : QString(), 3000); });
  ctl_->connectToDevice();
}

void BleLink::setupService() {
  svc_ = ctl_->createServiceObject(SERVICE, ctl_);
  if (!svc_) return lost(tr("This module has other firmware (3.50 or newer is needed)"), 5000);
  connect(svc_, &QLowEnergyService::characteristicChanged, this,
          [this](const QLowEnergyCharacteristic &, const QByteArray &v) { emit received(v); });
  // The module only sends when notifications are on, so wait for that before saying "open"
  connect(svc_, &QLowEnergyService::descriptorWritten, this, [this] {
    if (open_) return;
    open_ = true;
    emit opened();
  });
  connect(svc_, &QLowEnergyService::stateChanged, this, [this](QLowEnergyService::ServiceState s) {
    if (s != QLowEnergyService::RemoteServiceDiscovered) return;
    rx_ = svc_->characteristic(RX);
    secret_ = svc_->characteristic(SECRET);
    const auto cccd = svc_->characteristic(TX).descriptor(QBluetoothUuid::DescriptorType::ClientCharacteristicConfiguration);
    if (!rx_.isValid() || !cccd.isValid()) return lost(tr("This module has other firmware (3.50 or newer is needed)"), 5000);
    svc_->writeDescriptor(cccd, QLowEnergyCharacteristic::CCCDEnableNotification);
  });
  svc_->discoverDetails();
}

void BleLink::lost(const QString &why, int againMs) {
  if (open_) {
    open_ = false;
    emit closed();
  }
  emit status(why);
  again_.start(againMs);
}

void BleLink::send(const QByteArray &bytes) { write(rx_, bytes); }

void BleLink::sendSecret(const QByteArray &bytes) {
  // Older firmware can't do this: answer in its place. Never send a password over the open way
  if (!secret_.isValid()) emit received(bytes.left(bytes.indexOf(' ')) + " 404 0\n");
  else write(secret_, bytes);
}

void BleLink::write(const QLowEnergyCharacteristic &to, const QByteArray &bytes) {
  if (!open_ || !svc_) return;
  const int piece = qMax(20, ctl_->mtu() - 3);  // the most that fits in one Bluetooth packet
  for (int i = 0; i < bytes.size(); i += piece) svc_->writeCharacteristic(to, bytes.mid(i, piece));
}

void BleLink::upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) {
  uploadSound(this, address, name, wav, std::move(done));
}
