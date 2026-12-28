// upload.h - a sound to the SD card of the module: POST /api/samples/upload, the same as the web page does.
// Always over WiFi, also when the app itself is connected over Bluetooth: that would take minutes.
#pragma once
#include <QObject>

#include "Link.h"

void uploadSound(QObject *owner, const QString &address, const QString &name, const QByteArray &wav, Link::Uploaded done);
