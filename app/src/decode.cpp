#include "decode.h"

#include <QAudioBuffer>
#include <QAudioDecoder>
#include <QBuffer>
#include <QTimer>
#include <memory>

void decodeSound(const QByteArray &file, std::function<void(const Sound &)> done) {
  auto *dec = new QAudioDecoder;
  auto *in = new QBuffer(dec);  // belongs to dec: they are deleted together
  in->setData(file);
  in->open(QIODevice::ReadOnly);
  auto out = std::make_shared<Sound>();
  auto over = std::make_shared<bool>(false);
  auto finish = [dec, out, over, done] {  // the first of: the end, an error, too long, nothing happens
    if (*over) return;
    *over = true;
    dec->stop();
    dec->deleteLater();
    done(*out);
  };
  QObject::connect(dec, &QAudioDecoder::bufferReady, dec, [dec, out, finish] {
    while (dec->bufferAvailable()) {
      const QAudioBuffer b = dec->read();
      const QAudioFormat f = b.format();
      const int ch = f.channelCount(), size = f.bytesPerSample();
      if (!b.isValid() || ch < 1 || size < 1) continue;
      out->rate = uint32_t(f.sampleRate());
      const char *p = b.constData<char>();
      for (qsizetype i = 0; i < b.frameCount(); i++) {
        float sum = 0;
        for (int c = 0; c < ch; c++, p += size) sum += f.normalizedSampleValue(p);
        out->mono.push_back(sum / ch);
      }
    }
    if (out->rate && out->mono.size() > size_t(out->rate) * 20) finish();  // 4 s is the most we need
  });
  QObject::connect(dec, &QAudioDecoder::finished, dec, finish);
  QObject::connect(dec, qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), dec, finish);
  QTimer::singleShot(15000, dec, finish);
  dec->setSourceDevice(in);
  dec->start();
}
