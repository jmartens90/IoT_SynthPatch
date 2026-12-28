#include "DemoLink.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

static const char *const PRESETS[][2] = {
    {"Round Bass", "Bass"},  {"Flute", "Lead"},          {"Vinyl Pad", "Pad"},        {"Soft Piano", "Keys"},
    {"Bells", "Keys"},       {"Cello and Bells", "Keys"}, {"Key Runner", "Generative"}, {"Clock Hub", "Utilities"},
};

DemoLink::DemoLink(QObject *parent) : Link(parent) { clock_.start(); }

void DemoLink::start() {
  emit status(tr("Demo"));
  QTimer::singleShot(200, this, &Link::opened);
}

void DemoLink::send(const QByteArray &bytes) {
  for (const std::string &line : reader_.feed(bytes.constData(), size_t(bytes.size()))) {
    bleproto::Request r;
    if (!bleproto::parse(line, r)) continue;
    int st = 200;
    QByteArray body;
    if (r.verb == "PIN") st = lock_.tryCode(r.target, "123456", quint32(clock_.elapsed()));
    else if (!lock_.open()) st = 401;
    else if (!bleproto::allowed(r)) st = 403;
    else body = handle(r, st);
    const QByteArray all = QByteArray::fromStdString(bleproto::answerHead(r.id, st, size_t(body.size()))) + body;
    QTimer::singleShot(30, this, [this, all] {  // in small pieces, like Bluetooth
      for (int i = 0; i < all.size(); i += 180) emit received(all.mid(i, 180));
    });
  }
}

QByteArray DemoLink::handle(const bleproto::Request &r, int &status) {
  const QUrl url(QString::fromStdString(r.target));
  const QUrlQuery q(url);
  auto num = [&](const char *k) { return q.queryItemValue(QLatin1String(k)).toInt(); };
  const QString path = url.path();
  if (path == "/api/status") return statusJson();
  if (path == "/api/run") running_ = num("on") == 1;
  if (path == "/api/mute") mutes_ ^= 1 << (num("i") - 1);
  if (path == "/api/set") {
    const int ch = num("ch") & 1;
    if (q.hasQueryItem("mode")) hold_[ch] = q.queryItemValue("mode") == "hold";
    if (q.hasQueryItem("lock")) target_[ch] = target_[ch] * std::pow(2.0, 4.2 / 1200);
  }
  if (path == "/api/patches/load") {
    const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
    if (!saved_.contains(name)) status = 404;
    else active_ = name;
  }
  if (path == "/api/presets/load") active_ = PRESETS[qBound(0, num("i"), 7)][0];
  if (path.startsWith("/api/patches") || path == "/api/presets/load") return patchesJson();
  if (path == "/api/presets") {
    QJsonArray a;
    for (auto &p : PRESETS) a.append(QJsonObject{{"name", p[0]}, {"cat", p[1]}});
    return QJsonDocument(a).toJson(QJsonDocument::Compact);
  }
  return "ok";
}

QByteArray DemoLink::patchesJson() const {
  QJsonArray list;
  for (const QString &s : saved_) list.append(QJsonObject{{"name", s}, {"bytes", 900}});
  return QJsonDocument(QJsonObject{{"active", active_}, {"modified", false}, {"list", list}}).toJson(QJsonDocument::Compact);
}

QByteArray DemoLink::statusJson() const {
  const double t = clock_.elapsed() / 1000.0;
  QJsonArray ch;
  for (int i = 0; i < 2; i++) {
    const double err = hold_[i] ? 0.15 * std::sin(t * 0.7 + i) : 4.2 + 1.5 * std::sin(t * 0.1 + i);
    ch.append(QJsonObject{{"hz", target_[i] * std::pow(2.0, err / 1200)}, {"signal", true}, {"target", target_[i]},
                          {"err", err}, {"mode", hold_[i] ? "hold" : "free"}});
  }
  const QJsonObject seq{{"running", running_}, {"step", running_ ? int(t * 4) % 16 : 0}, {"bpm", 120.0}};
  return QJsonDocument(QJsonObject{{"ch", ch}, {"seq", seq}, {"mutes", mutes_}, {"sht", true},
                                   {"temp", 22.4 + 0.4 * std::sin(t / 20)}, {"rh", 41.0 + std::sin(t / 30)},
                                   {"fw", "driftlog-demo"}}).toJson(QJsonDocument::Compact);
}
