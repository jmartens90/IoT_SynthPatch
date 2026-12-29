#include "DemoLink.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <cstring>

#include "logpart.h"
#include "patchio.h"
#include "toolview.h"
#include "presets.h"
#include "templates.h"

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

DemoLink::DemoLink(QObject *parent, bool code) : Link(parent), code_(code) {
  clock_.start();
  saved_ = {{"Vinyl Pad", preset("Vinyl Pad")}, {"My bass", preset("Round Bass")}, {"Slow strings", preset("Cello")}};
  loadText(saved_[active_]);
}

void DemoLink::start() {
  emit status(tr("Demo"));
  QTimer::singleShot(200, this, &Link::opened);
}

void DemoLink::send(const QByteArray &bytes) { answer(bytes, false); }
void DemoLink::sendSecret(const QByteArray &bytes) { answer(bytes, true); }

void DemoLink::answer(const QByteArray &bytes, bool secret) {
  for (const std::string &line : reader_.feed(bytes.constData(), size_t(bytes.size()))) {
    bleproto::Request r;
    if (!bleproto::parse(line, r)) continue;
    int st = 200;
    QByteArray body;
    if (r.verb == "PIN") st = lock_.tryCode(r.target, "123456", quint32(clock_.elapsed()));
    else if (code_ && !lock_.open()) st = 401;
    else if (!(secret ? bleproto::allowedSecret(r) : bleproto::allowed(r))) st = 403;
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
  if (path == "/api/wifi/scan") scan_.start();
  if (path == "/api/wifi/add") nets_.removeAll(q.queryItemValue("ssid", QUrl::FullyDecoded)), nets_ << q.queryItemValue("ssid", QUrl::FullyDecoded);
  if (path == "/api/wifi") {
    const bool ready = scan_.isValid() && scan_.elapsed() > 1000;
    QJsonArray found;
    if (ready)
      for (const auto &n : {std::pair("Home", -52), std::pair("Studio", -58), std::pair("Neighbours", -71), std::pair("Home", -80), std::pair("Caf\u00e9 5G", -84)})
        found.append(QJsonObject{{"ssid", n.first}, {"rssi", n.second}});
    return QJsonDocument(QJsonObject{{"state", "connected"}, {"ssid", nets_.last()}, {"ip", "192.168.1.20"}, {"scanning", !ready},
                                     {"saved", QJsonArray::fromStringList(nets_)}, {"scan", found}}).toJson(QJsonDocument::Compact);
  }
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
  if (path == "/api/patches/new") templates::clear(patch_), active_.clear(), modified_ = true;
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
  if (path == "/api/setlist/edit") {
    const QString line = (q.queryItemValue("preset") == "1" ? "P:" : "S:") + name;
    const int at = num("at"), has = bay_.indexOf(line);
    if (q.hasQueryItem("remove")) bay_.removeAt(at);
    else if (has >= 0 && at < bay_.size()) bay_.swapItemsAt(at, has);
    else if (at == bay_.size() && has < 0) bay_.append(line);
    else if (at < bay_.size()) bay_[at] = line;
  }
  if (path == "/api/setlist/step") {
    const bool on = !active_.isEmpty();
    int i = on ? int(qMax(bay_.indexOf("S:" + active_), bay_.indexOf("P:" + active_))) : -1;
    if (!bay_.isEmpty()) {
      i = (i + num("d") + int(bay_.size())) % int(bay_.size());
      active_ = bay_[i].mid(2);
      loadText(bay_[i][0] == 'S' ? saved_[active_] : std::string(preset(active_.toUtf8().constData())));
    }
  }
  if (path == "/api/setlist" || path == "/api/setlist/edit") return bay_.join('\n').toUtf8() + '\n';
  if (path == "/api/rules" && r.verb == "POST" && !switcher::fromText(q.queryItemValue("v").toStdString(), rules_[qBound(1, num("i"), switcher::RULES) - 1])) status = 400;
  if (path == "/api/rules") {
    QByteArray t;
    for (const auto &x : rules_) t += QByteArray::fromStdString(switcher::toText(x)) + '\n';
    return t;
  }
  if (path == "/api/samples") {
    QJsonArray files, pads;
    for (const QString &n : sounds_) files.append(QJsonObject{{"name", n}, {"bytes", 20044}});
    for (const auto &p : patch_.pads) pads.append(!p.file[0] ? "" : sounds_.contains(p.file) ? "ok" : "not on the card");
    return QJsonDocument(QJsonObject{{"sd", true}, {"free_kb", 900}, {"files", files}, {"pads", pads}}).toJson(QJsonDocument::Compact);
  }
  if (path == "/api/log") return logPart(q.queryItemValue("from").toUInt());
  if (path == "/api/seqbank") bank_[(num("s") - 1) & 1] = qBound(1, num("b"), 8);
  if (path == "/api/tool") return tool(r, q);
  if (path == "/api/patch/start") {
    if (templates::start(patch_, q.queryItemValue("t", QUrl::FullyDecoded).toStdString())) modified_ = true;
    else status = 404;
    return "ok";
  }
  if (path == "/api/patch" && r.verb == "GET")
    return "{\"name\":\"" + active_.toUtf8() + "\",\"modified\":" + (modified_ ? "true" : "false") +
           ",\"values\":" + QByteArray::fromStdString(patchio::toJson(patch_, q.hasQueryItem("short"), q.queryItemValue("part").toUtf8().constData())) + "}";
  if (path == "/api/patch") {
    for (const auto &kv : q.queryItems(QUrl::FullyDecoded))
      if (kv.first != "brief" && !patchio::set(patch_, kv.first.toStdString(), kv.second.toStdString())) status = 400;
    modified_ = true;
  }
  return "ok";
}

// Five days of a room that gets colder at night, and two VCOs that follow it. On the third day someone played
QByteArray DemoLink::logPart(uint32_t from) const {
  const auto now = uint32_t(QDateTime::currentSecsSinceEpoch());
  const logpart::Range r = logpart::range(from, now - 5 * 86400, now);
  QByteArray t;
  for (uint32_t m = r.from; m < r.to; m += 60) {
    const double day = m / 86400.0 * 2 * M_PI, warm = 21.8 - 1.6 * std::cos(day) + 0.25 * std::sin(day * 11);
    t += QByteArray::number(m) + ',' + QByteArray::number(int(warm * 100)) + ',' + QByteArray::number(int((44 - 3 * std::cos(day + 1)) * 100));
    const bool played = now - m > 2 * 86400 && now - m < 2 * 86400 + 5400;
    for (double slope : {8.9, 8.3})
      t += played ? QByteArray(",,") : ',' + QByteArray::number(26162.56 * std::pow(2.0, (warm - 21.8) * slope / 1200), 'f', 2) + ',' + QByteArray::number(int((warm - 21.8) * slope * 100));
    t += '\n';
  }
  return t + QByteArray::fromStdString(logpart::lastLine(r));
}

void DemoLink::upload(const QString &, const QString &name, const QByteArray &wav, Uploaded done) {
  QTimer::singleShot(300, this, [this, name, wav, done] {
    if (!wav.startsWith("RIFF")) return done(400, "that is not a WAV file it can read");
    if (!sounds_.contains(name)) sounds_ << name;
    done(200, name.toUtf8());
  });
}

// The calibration page as the real module sends it, with a VCO that slowly comes into tune
QByteArray DemoLink::tool(const bleproto::Request &r, const QUrlQuery &q) {
  if (q.hasQueryItem("open")) tool_ = q.queryItemValue("open").toInt(), toolLine_ = {"L", "3.0 ct", "10.0 ct"};
  if (q.hasQueryItem("close")) tool_ = 0;
  const int d = q.queryItemValue("d").toInt();
  const QString line = q.queryItemValue("line", QUrl::FullyDecoded);
  if (line == "Input" && d) toolLine_[0] = toolLine_[0] == "L" ? "R" : "L";
  if (line == "Tolerance") toolLine_[1] = QString::number(toolLine_[1].split(' ')[0].toDouble() + d * 0.5, 'f', 1) + " ct";
  if (r.verb == "POST") return "ok";
  static const char *const NAMES[] = {"", "VCO calibration", "Piano sweep", "Oscillator monitor", "Multi-octave drift", "88-key drift"};
  ToolView v;
  if (!tool_) return QByteArray::fromStdString(v.json(0));
  v.title = NAMES[tool_], v.height = 121;
  const double ct = 38 * std::exp(-std::fmod(clock_.elapsed() / 1000.0, 20) / 5);
  char b[32];
  std::snprintf(b, sizeof b, "%+.1f ct from C4", ct);
  v.texts = {{8, 2, col::TEXT, false, false, "1. Tune the VCO to C4 with its knob"}, {8, 20, col::DIM, false, false, "   V/oct out 0.00 V, SW3 menu: -5..+5"},
             {8, 40, col::TEXT, true, false, "C4"}, {110, 48, ct < 10 ? col::GOOD : col::WARN, false, false, b},
             {8, 98, col::DIM, false, false, "starts by itself within 50 ct"}};
  v.lines = {{"Input", toolLine_[0].toStdString(), true}, {"Measure", "Scale", true}, {"Start measuring", "", false}, {"Run", "continuous", true},
             {"Octaves", "5", true}, {"Speed", "slow", true}, {"Tolerance", toolLine_[1].toStdString(), true}, {"Max jitter", toolLine_[2].toStdString(), true},
             {"0 V note", "C4", true}, {"SCALE CW makes", "wider", true}, {"Mute CV outs", "Yes", true}};
  return QByteArray::fromStdString(v.json(tool_));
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
  const QJsonObject seq{{"running", running_}, {"step", running_ ? int(t * 4) % 16 : 0}, {"bpm", double(patch_.clock.bpm)}, {"bank", bank_[0]}, {"bank2", bank_[1]},
                       {"walk", QJsonArray{QJsonArray{double(int(t * 4)), t * 4 - int(t * 4), running_ ? 250 : 0, 16, 0}, QJsonArray{0, 0, 0, 1, 0}}}};
  QJsonArray cv;
  for (int i = 0; i < 8; i++) cv.append(patch::outCentre(i) + 2.4 * std::sin(t * (0.6 + i * 0.13) + i));
  return QJsonDocument(QJsonObject{{"ch", ch}, {"seq", seq}, {"engine", QJsonObject{{"load", 42}}}, {"cv", cv}, {"sht", true},
                                   {"temp", 22.4 + 0.4 * std::sin(t / 20)}, {"rh", 41.0 + std::sin(t / 30)},
                                   {"test", QJsonObject{{"on", 1}, {"keys", 1}, {"elapsed", 30900 + int(t)}, {"duration", 86400}, {"done", 51}, {"planned", 144}, {"failed", 0}}},
                                   {"fw", "driftlog-demo"}}).toJson(QJsonDocument::Compact);
}
