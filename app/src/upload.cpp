#include "upload.h"

#include <QHttpMultiPart>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QUrl>

void uploadSound(QObject *owner, const QString &address, const QString &name, const QByteArray &wav, Link::Uploaded done) {
  if (address.isEmpty()) return done(0, {});
  auto *net = new QNetworkAccessManager(owner);
  net->setProxy(QNetworkProxy::NoProxy);
  auto *parts = new QHttpMultiPart(QHttpMultiPart::FormDataType, net);
  QHttpPart file;
  file.setHeader(QNetworkRequest::ContentTypeHeader, "audio/wav");
  file.setHeader(QNetworkRequest::ContentDispositionHeader, "form-data; name=\"file\"; filename=\"s.wav\"");
  file.setBody(wav);
  parts->append(file);
  QNetworkRequest q(QUrl::fromEncoded("http://" + address.toUtf8() + "/api/samples/upload?name=" + QUrl::toPercentEncoding(name)));
  q.setTransferTimeout(30000);
  QNetworkReply *r = net->post(q, parts);
  QObject::connect(r, &QNetworkReply::finished, net, [net, r, done] {
    net->deleteLater();
    done(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
  });
}
