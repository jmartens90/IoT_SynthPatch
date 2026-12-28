#include "DemoLink.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <cstring>

#include "patchio.h"
#include "presets.h"

static const char *preset(const char *name) {
  for (const auto &p : presets::LIST)
    if (!std::strcmp(p.name, name)) return p.text;
  return "";
}

// The same as loading a patch in the module (applyPatchText in webpatch.cpp)
void DemoLink::loadText(const std::string &text) {
  patch_.defaults();
  for (int i = 0; i < patch::NUM_OUT; i++) patch_.out[i].mode = patch::OutMode::Off, patch_.out[i].trigger = uint8_t(i);
  patchio::applyControls(patch_, text);
}

DemoLink::DemoLink(QObject *parent) : Link(parent) {
  clock_.start();
  saved_ = {{"Vinyl Pad", preset("Vinyl Pad")}, {"My bass", preset("Round Bass")}, {"Slow strings", preset("Cello")}};
  loadText(saved_[active_]);
}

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
  if (path == "/api/set") {
    const int ch = num("ch") & 1;
    if (q.hasQueryItem("mode")) hold_[ch] = q.queryItemValue("mode") == "hold";
    if (q.hasQueryItem("lock")) target_[ch] = target_[ch] * std::pow(2.0, 4.2 / 1200);
  }
  const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
  if (path == "/api/patches/load") {
    if (!saved_.contains(name)) status = 404;
    else active_ = name, loadText(saved_[name]), modified_ = false;
  }
  if (path == "/api/patches/save") saved_[name] = patchio::toText(patch_), active_ = name, modified_ = false;
  if (path == "/api/patches/new") patch_.defaults(), active_.clear(), modified_ = true;
  if (path == "/api/presets/load") {
    const auto &p = presets::LIST[qBound(0, num("i"), int(presets::COUNT) - 1)];
    active_ = p.name, loadText(p.text), modified_ = true;
  }
  if (path.startsWith("/api/patches") || path == "/api/presets/load") return patchesJson();
  if (path == "/api/presets") {
    QJsonArray a;
    for (const auto &p : presets::LIST) a.append(QJsonObject{{"name", p.name}, {"cat", p.category}});
    return QJsonDocument(a).toJson(QJsonDocument::Compact);
  }
  if (path == "/api/patch" && r.verb == "GET")
    return "{\"name\":\"" + active_.toUtf8() + "\",\"modified\":" + (modified_ ? "true" : "false") +
           ",\"values\":" + QByteArray::fromStdString(patchio::toJson(patch_, true)) + "}";
  if (path == "/api/patch") {
    for (const auto &kv : q.queryItems(QUrl::FullyDecoded))
      if (kv.first != "brief" && !patchio::set(patch_, kv.first.toStdString(), kv.second.toStdString())) status = 400;
    modified_ = true;
  }
  return "ok";
}

QByteArray DemoLink::patchesJson() const {
  QJsonArray list;
  for (const QString &s : saved_.keys()) list.append(QJsonObject{{"name", s}, {"bytes", 900}});
  return QJsonDocument(QJsonObject{{"active", active_}, {"modified", modified_}, {"list", list}}).toJson(QJsonDocument::Compact);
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
  return QJsonDocument(QJsonObject{{"ch", ch}, {"seq", seq}, {"sht", true},
                                   {"temp", 22.4 + 0.4 * std::sin(t / 20)}, {"rh", 41.0 + std::sin(t / 30)},
                                   {"fw", "driftlog-demo"}}).toJson(QJsonDocument::Compact);
}
