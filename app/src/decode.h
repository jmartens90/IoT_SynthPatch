// decode.h - reads any sound the phone itself can play (m4a, mp3, ogg...). A WAV doesn't need this: sound.h
#pragma once
#include <QByteArray>
#include <functional>

#include "sound.h"

void decodeSound(const QByteArray &file, std::function<void(const Sound &)> done);
