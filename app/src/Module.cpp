#include "Module.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "sequencer.h"
#include "templates.h"

// The settings of this app that hold where the blocks of a patch are
static QString placesKey(const QString &patch) { return "board/" + (patch.isEmpty() ? QStringLiteral("_") : patch); }

Module::Module(Link *link, QObject *parent) : QObject(parent), link_(link) {
  connect(link_, &Link::status, this, [this](const QString &t) {
    linkText_ = t;
    emit linkChanged();
  });
  connect(link_, &Link::opened, this, [this] {
    drop();
    open_ = true;
    const QString known = QSettings().value("code").toString();  // typed in an earlier time
    if (!link_->needsCode()) enter();
    else if (known.isEmpty()) needCode_ = true;
    else tryCode(known, false);
    emit linkChanged();
  });
  connect(link_, &Link::closed, this, [this] {
    drop();
    open_ = false;
    emit linkChanged();
  });
  connect(link_, &Link::received, this, [this](const QByteArray &b) {
    for (const Answer &a : reader_.feed(b.constData(), size_t(b.size()))) {
      if (!busy_ || a.id != id_) continue;  // too late, we stopped waiting for it
      busy_ = false;
      timeout_.stop();
      const Done done = queue_.takeFirst().done;
      if (done) done(a.status, QByteArray::fromStdString(a.body));
      next();
    }
  });
  time_.start();
  count_.setSingleShot(true);
  count_.setTimerType(Qt::PreciseTimer);
  connect(&count_, &QTimer::timeout, this, &Module::countAlong);
  poll_.setInterval(1000);
  connect(&poll_, &QTimer::timeout, this, &Module::askLive);
  toolPoll_.setInterval(500);
  connect(&toolPoll_, &QTimer::timeout, this, &Module::askTool);
  timeout_.setSingleShot(true);
  connect(&timeout_, &QTimer::timeout, this, [this] {
    busy_ = false;
    const Done done = queue_.isEmpty() ? Done() : queue_.takeFirst().done;
    if (done) done(504, {});  // 504 = no answer in time
    next();
  });
}

void Module::drop() {
  reader_.reset();
  queue_.clear();
  busy_ = false;
  timeout_.stop();
  poll_.stop();
  toolPoll_.stop();
  tool_.clear();
  emit toolChanged();
  ready_ = needCode_ = false;
  edits_.clear();
  forgetUndo();
  template_ = false;
  count_.stop();
  walk_[0] = walk_[1] = Walk();
  stepNow_[0] = stepNow_[1] = -1;
  editsOut_ = 0;
  rigReady_ = false;
  rev_++;
  emit rigChanged();
}

// ---------------------------------------------------------------- questions and answers
void Module::ask(const QByteArray &text, Done done) {
  if (!open_) return;
  queue_.append({text, std::move(done)});
  next();
}

void Module::next() {
  if (busy_ || queue_.isEmpty()) return;
  busy_ = true;
  id_ = id_ % 99999 + 1;
  const QByteArray line = QByteArray::number(id_) + ' ' + queue_.first().text + '\n';
  const bool secret = queue_.first().secret;
  timeout_.start(secret ? 60000 : 12000);  // the first time you still have to type the code for the pairing
  if (secret) link_->sendSecret(line);
  else link_->send(line);
}

void Module::act(const QByteArray &text) {
  ask(text, [this](int status, const QByteArray &body) {
    if (status == 504 || status == 502) emit message(tr("The module didn't answer"));
    else if (status != 200) emit message(body.isEmpty() ? tr("Not possible now") : QString::fromUtf8(body));
    askLive();
  });
}

// ---------------------------------------------------------------- the code from the module's screen
void Module::enterCode(const QString &code) { tryCode(code.trimmed(), true); }

void Module::tryCode(const QString &code, bool typed) {
  ask("PIN " + code.toLatin1(), [this, code, typed](int status, const QByteArray &) {
    needCode_ = status != 200;
    if (status == 200) {
      QSettings().setValue("code", code);
      enter();
    } else if (status == 429) {
      emit message(tr("Too many wrong codes. Wait a minute"));
    } else if (typed) {
      emit message(status == 403 ? tr("That is not the code") : tr("The module didn't answer"));
    }
    emit linkChanged();
  });
}

void Module::enter() {
  ready_ = true;
  needCode_ = false;
  poll_.start();
  askLive();
  askPatches();
  readPatch();
  readBay();
  askWifi();
}

// ---------------------------------------------------------------- the WiFi of the module
void Module::askWifi() {
  ask("GET /api/wifi", [this](int status, const QByteArray &body) {
    if (status != 200) return;  // firmware before 3.54
    const QVariantMap w = QJsonDocument::fromJson(body).object().toVariantMap();
    const QStringList saved = w["saved"].toStringList();
    const QString ssid = w["ssid"].toString(), ip = w["ip"].toString();
    // Learned over Bluetooth, useful when you switch to WiFi
    if (!ip.isEmpty() && ip != "0.0.0.0") QSettings().setValue("address", ip);
    QVariantList nets;
    QStringList seen;  // two routers can have the same name
    for (const QVariant &v : w["scan"].toList()) {
      const QString name = v.toMap()["ssid"].toString();
      const int dbm = v.toMap()["rssi"].toInt();
      if (name.isEmpty() || seen.contains(name)) continue;
      seen << name;
      const QString how = dbm > -60 ? tr("strong") : dbm > -75 ? tr("good") : tr("weak");
      const bool here = name == ssid && w["state"] == "connected";
      nets.append(QVariantMap{{"title", name}, {"on", here}, {"sub", here ? tr("connected") : saved.contains(name) ? tr("saved, %1").arg(how) : how}});
    }
    const bool busy = w["scanning"].toBool() && wifiTries_ > 0;
    wifi_ = {{"ssid", ssid}, {"ip", ip}, {"state", w["state"]}, {"saved", saved}, {"nets", nets}, {"busy", busy}};
    emit wifiChanged();
    if (busy) {
      wifiTries_--;
      QTimer::singleShot(1500, this, &Module::askWifi);
    }
  });
}

void Module::scanWifi() {
  wifiTries_ = 8;
  ask("POST /api/wifi/scan");
  QTimer::singleShot(500, this, &Module::askWifi);  // it starts a moment later
}

void Module::addWifi(const QString &ssid, const QString &password) {
  const QByteArray name = ssid.toUtf8();
  if (name.isEmpty() || name.size() > 32) return emit message(tr("The name of a network has 1 to 32 characters"));
  if (!password.isEmpty() && (password.toUtf8().size() < 8 || password.toUtf8().size() > 63))
    return emit message(tr("A WiFi password has 8 to 63 characters"));
  if (!open_) return;
  const QByteArray text = "POST /api/wifi/add?ssid=" + QUrl::toPercentEncoding(ssid) + "&pass=" + QUrl::toPercentEncoding(password);
  queue_.append({text, [this, ssid](int status, const QByteArray &) {
    if (status == 404) return emit message(tr("Not possible with this firmware. It needs 3.54"));
    if (status != 200) return emit message(status == 504 ? tr("The phone and the module were not paired") : tr("The module didn't take it"));
    emit message(tr("Saved. The module tries %1 now").arg(ssid));
    emit wifiAdded();
    QTimer::singleShot(8000, this, &Module::askWifi);
  }, true});
  next();
}

// ---------------------------------------------------------------- live values
void Module::askLive() {
  if (!ready_ || !queue_.isEmpty()) return;
  const qint64 asked = time_.elapsed();
  ask("GET /api/status", [this, asked](int status, const QByteArray &body) {
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (status != 200 || o.isEmpty()) return;  // keep the old values, the next second brings new ones
    live_ = o.toVariantMap();
    syncWalk((asked + time_.elapsed()) / 2);  // the module read them somewhere between asking and now
    emit liveChanged();
  });
}

// The live values come once per second, a step of a sequencer takes a tenth of that. So we count along:
// the module says where each sequencer is and how fast it goes, and in between this timer moves it.
void Module::syncWalk(qint64 readAt) {
  const QJsonObject seq = QJsonObject::fromVariantMap(live_["seq"].toMap());
  const QJsonArray walks = seq["walk"].toArray();
  for (int q = 0; q < 2; q++) {
    Walk &w = walk_[q];
    const QJsonArray a = walks.at(q).toArray();
    if (a.size() < 5 || !seq["running"].toBool()) {
      w = Walk();
      // firmware before 3.55: only the step of that moment
      stepNow_[q] = a.isEmpty() && seq["running"].toBool() ? seq[q ? "step2" : "step"].toInt(-1) : -1;
      continue;
    }
    const double ms = a[2].toDouble();
    const int sign = ms < 0 ? -1 : 1;
    const double pos = sign * a[0].toDouble() + a[1].toDouble();
    const double guess = w.pos + w.rate * double(readAt - w.at);
    // Bluetooth is not always equally fast. A small difference is that, so follow it slowly
    const bool close = w.rate > 0 && ms != 0 && sign == w.sign && std::abs(pos - guess) < 1;
    w.pos = close ? guess + 0.25 * (pos - guess) : pos;
    w.at = readAt;
    w.rate = ms == 0 ? 0 : 1 / std::abs(ms);
    w.sign = sign, w.steps = std::max(1, a[3].toInt()), w.dir = a[4].toInt();
  }
  emit walkChanged();
  countAlong();
}
void Module::countAlong() {
  double wait = 1e9;
  bool moved = false;
  for (int q = 0; q < 2; q++) {
    const Walk &w = walk_[q];
    if (w.rate <= 0) {
      if (!live_["seq"].toMap()["walk"].toList().isEmpty() && stepNow_[q] >= 0) stepNow_[q] = -1, moved = true;
      continue;
    }
    const double pos = w.pos + w.rate * double(time_.elapsed() - w.at), count = std::floor(pos);
    const int step = Sequencer::position(int64_t(count) * w.sign, w.steps, uint8_t(w.dir));
    if (step != stepNow_[q]) stepNow_[q] = step, moved = true;
    wait = std::min(wait, (count + 1 - pos) / w.rate);
  }
  if (moved) emit walkChanged();
  // no answer for a while: stop, don't show steps that we only guess
  if (wait < 1e8 && time_.elapsed() - std::max(walk_[0].at, walk_[1].at) < 6000) count_.start(int(std::ceil(wait)) + 1);
  else count_.stop();
}

// ---------------------------------------------------------------- patches
void Module::askPatches() {
  ask("GET /api/patches", [this](int status, const QByteArray &body) {
    if (status == 200) setPatches(body);
  });
  ask("GET /api/presets?short=1", [this](int status, const QByteArray &body) {
    if (status != 200) return;
    presets_.clear();
    int i = 0;
    for (const QJsonValue &v : QJsonDocument::fromJson(body).array())
      presets_.append(QVariantMap{{"name", v["name"].toString()}, {"cat", v["cat"].toString()}, {"preset", i++}});
    rebuild();
  });
}

void Module::setPatches(const QByteArray &json) {
  const QJsonObject o = QJsonDocument::fromJson(json).object();
  if (!o.contains("list")) return;
  active_ = o["active"].toString();
  modified_ = o["modified"].toBool();
  saved_.clear();
  for (const QJsonValue &v : o["list"].toArray())
    saved_.append(QVariantMap{{"name", v["name"].toString()}, {"cat", tr("Saved")}, {"preset", -1}});
  rebuild();
}

void Module::rebuild() {
  // Mark the patch that plays. A saved patch can have the name of a built-in one: then mark only the first
  patches_.clear();
  bool found = false;
  for (const QVariant &v : saved_ + presets_) {
    QVariantMap p = v.toMap();
    p["on"] = !found && p["name"] == active_;
    found = found || p["on"].toBool();
    patches_.append(p);
  }
  emit patchesChanged();
}

void Module::loadPatch(const QVariantMap &p) {
  const int preset = p["preset"].toInt();
  const QByteArray where = preset >= 0 ? "/api/presets/load?i=" + QByteArray::number(preset)
                                       : "/api/patches/load?name=" + QUrl::toPercentEncoding(p["name"].toString());
  edits_.clear();  // of the patch we leave
  forgetUndo();
  editCount_++;       // an answer that is still on its way is about the old patch
  rigReady_ = false;  // the board shows "Reading the patch" until the new one is in
  rev_++;
  emit rigChanged();
  ask("POST " + where, [this](int status, const QByteArray &body) {
    if (status != 200) return emit message(tr("Could not load that patch"));
    setPatches(body);  // the answer is the list again, with the new active one
  });
  readPatch();
}

bool Module::isSaved(const QString &name) const {
  for (const QVariant &p : saved_)
    if (p.toMap()["name"].toString().compare(name.trimmed(), Qt::CaseInsensitive) == 0) return true;  // the SD card sees no capitals
  return false;
}

void Module::savePatch(const QString &name) {
  const QString clean = QString::fromStdString(patchio::cleanName(name.toStdString()));
  if (clean.isEmpty()) return emit message(tr("Give it a name first"));
  sendEdits(true);  // what you changed a moment ago belongs in it too
  ask("POST /api/patches/save?name=" + QUrl::toPercentEncoding(clean), [this, clean](int status, const QByteArray &body) {
    if (status != 200) return emit message(body.isEmpty() ? tr("Could not save it") : QString::fromUtf8(body));
    const QVariantMap where = places();
    rigName_ = clean;
    setPatches(body);
    if (!where.isEmpty()) setPlaces(where);  // the new name keeps the board as it is
    emit message(tr("Saved as %1").arg(clean));
  });
}

void Module::newPatch() {
  edits_.clear();
  forgetUndo();
  QSettings().remove(placesKey(QString()));
  editCount_++;
  rigReady_ = false;
  rev_++;
  emit rigChanged();
  ask("POST /api/patches/new", [this](int status, const QByteArray &body) {
    if (status != 200) return emit message(tr("Could not start a new patch"));
    setPatches(body);
  });
  readPatch();
}

// ---------------------------------------------------------------- building
void Module::readPatch() {
  const int then = editCount_;
  ask("GET /api/patch?short=1", [this, then](int status, const QByteArray &body) {
    if (status == 403) return emit message(tr("Building needs firmware 3.51 or newer on the module"));
    if (status != 200) return emit message(tr("Could not read the patch"));
    ask("GET /api/patch?part=seq", [this, then, body](int status, const QByteArray &sequences) {
      if (then != editCount_) return readPatch();  // you changed something meanwhile: this is too old
      setRig(body, status == 200 ? sequences : QByteArray());
    });
  });
}

// The patch comes in two answers: all settings, and then the notes of the sequencers
void Module::setRig(const QByteArray &json, const QByteArray &sequences) {
  const QJsonObject o = QJsonDocument::fromJson(json).object();
  if (o["values"].toObject().isEmpty()) return emit message(tr("Could not read the patch"));
  rig_.clear();
  auto text = [](const QJsonValue &v) {
    if (v.isString()) return v.toString();
    if (!v.isArray()) return QString::number(v.toDouble(), 'g', 7);
    QStringList notes;  // [48,0,51] -> "48,0,51"
    for (const QJsonValue &n : v.toArray()) notes.append(QString::number(n.toInt()));
    return notes.join(',');
  };
  for (const QJsonObject &v : {o["values"].toObject(), QJsonDocument::fromJson(sequences).object()["values"].toObject()})
    for (auto it = v.begin(); it != v.end(); ++it) rig_.load(it.key().toStdString(), text(*it).toStdString());
  rig_.loaded();
  const QString name = o["name"].toString();
  if (name != rigName_ && !template_) forgetUndo();  // somebody loaded another patch on the module
  rigName_ = name;
  auto now = rig_.values();
  if (template_) {
    template_ = false;
    Step step{{}, knownLoose_, 0};
    for (const auto &k : known_)
      if (now[k.first] != k.second) step.old.push_back(k);
    undo_.push_back(std::move(step));
  }
  known_ = std::move(now);
  knownLoose_ = rig_.loose();
  rigReady_ = true;
  rev_++;
  modified_ = o["modified"].toBool();
  emit rigChanged();
  emit patchesChanged();
}

void Module::changed(const rig::Edits &all) {
  rig::Edits edits;
  for (const auto &e : all) {
    if (e.first.rfind("rule", 0) != 0) {
      edits.push_back(e);
      continue;
    }
    // a rule is not a setting of the patch: it has its own address
    ask("POST /api/rules?i=" + QByteArray::fromStdString(e.first.substr(4) + "&v=" + e.second), [this](int status, const QByteArray &) {
      if (status == 200) return;
      emit message(status == 403 ? tr("Rules need firmware 3.52 or newer on the module") : tr("The module didn't take that rule"));
      readBay();
    });
    rev_++;
    emit rigChanged();
  }
  remember(edits);
  queueEdits(edits);
}

// For Undo. The change is in rig_ already, known_ still has the old values
void Module::remember(const rig::Edits &edits) {
  Step step{{}, knownLoose_, QDateTime::currentMSecsSinceEpoch()};
  for (const auto &e : edits) {
    std::string &old = known_[e.first];
    const std::string now = rig_.value(e.first);
    if (old != now) step.old.push_back({e.first, old}), old = now;
  }
  if (step.old.empty() && step.loose == rig_.loose()) return;
  knownLoose_ = rig_.loose();
  // a slider gives many small changes: together they are one step
  if (!undo_.empty() && step.old.size() == 1 && step.loose == knownLoose_) {
    Step &last = undo_.back();
    if (last.old.size() == 1 && last.old[0].first == step.old[0].first && step.when - last.when < 1500) {
      last.when = step.when;
      return;
    }
  }
  undo_.push_back(std::move(step));
  if (undo_.size() > 50) undo_.erase(undo_.begin());
}
void Module::forgetUndo() {
  undo_.clear();
  knownLoose_.clear();
  rig_.setLoose({});
}
void Module::undo() {
  if (undo_.empty() || template_) return;
  const Step step = std::move(undo_.back());
  undo_.pop_back();
  rig_.restore(step.old);
  rig_.setLoose(step.loose);
  knownLoose_ = step.loose;
  for (const auto &e : step.old) known_[e.first] = e.second;
  rev_++;
  emit rigChanged();
  queueEdits(step.old);
}

void Module::queueEdits(const rig::Edits &edits) {
  if (edits.empty()) return;
  editCount_++;
  for (const auto &e : edits) {
    // The same setting again: the new value goes to the end, so the order stays the order of the taps
    edits_.erase(std::remove_if(edits_.begin(), edits_.end(), [&](const auto &x) { return x.first == e.first; }), edits_.end());
    edits_.push_back(e);
  }
  rev_++;
  emit rigChanged();
  if (!modified_) {
    modified_ = true;
    emit patchesChanged();
  }
  sendEdits(false);
}

// One question can carry many settings, but the module reads lines of at most 512 characters.
// Not all = one at a time, so that a slider can't fill the queue.
void Module::sendEdits(bool all) {
  while (!edits_.empty() && (all || !editsOut_)) {
    QByteArray q = "POST /api/patch?brief=1";
    size_t n = 0;
    for (; n < edits_.size() && q.size() < 380; n++)
      q += '&' + QByteArray::fromStdString(edits_[n].first) + '=' + QUrl::toPercentEncoding(QString::fromStdString(edits_[n].second), ",");
    edits_.erase(edits_.begin(), edits_.begin() + long(n));
    editsOut_++;
    ask(q, [this](int status, const QByteArray &) {
      editsOut_--;
      if (status == 200) return sendEdits(false);
      emit message(tr("The module didn't take that change"));
      edits_.clear();
      readPatch();  // show what it really has
    });
  }
}

static QString text(const std::string &s) { return QString::fromStdString(s); }
static QVariantList tiles(const std::vector<rig::Tile> &list) {
  static const char *const KINDS[] = {"open", "pick", "several", "number", "flip"};
  QVariantList r;
  for (const rig::Tile &t : list)
    r.append(QVariantMap{{"kind", KINDS[t.kind]}, {"id", text(t.id)}, {"title", text(t.title)}, {"value", text(t.value)},
                         {"sub", text(t.sub)}, {"on", t.on}, {"then", text(t.then)}, {"curve", text(t.curve)}, {"tint", text(t.tint)}});
  return r;
}
QVariantList Module::grid(const QString &section) { return tiles(rig_.grid(section.toStdString())); }
QVariantList Module::detail(const QString &id) { return tiles(rig_.detail(id.toStdString())); }
QString Module::title(const QString &id) { return text(rig_.title(id.toStdString())); }
QVariantList Module::choices(const QString &id) {
  QVariantList r;
  for (const rig::Choice &c : rig_.choices(id.toStdString()))
    r.append(QVariantMap{{"value", c.value}, {"title", text(c.text)}, {"sub", text(c.sub)}, {"group", text(c.group)}, {"on", c.on}});
  return r;
}
QVariantMap Module::number(const QString &id) {
  const rig::Number n = rig_.number(id.toStdString());
  return {{"title", text(n.title)}, {"text", text(n.text)}, {"pos", n.pos}};
}
bool Module::choose(const QString &id, int value) {
  changed(rig_.choose(id.toStdString(), value));
  if (rig_.problem().empty()) return true;
  emit message(text(rig_.problem()));
  return false;
}
void Module::flip(const QString &id) { changed(rig_.flip(id.toStdString())); }
void Module::slide(const QString &id, double pos) { changed(rig_.slide(id.toStdString(), pos)); }
void Module::nudge(const QString &id, int steps) { changed(rig_.nudge(id.toStdString(), steps)); }

QVariantMap Module::curve(const QString &id) {
  const rig::Curve c = rig_.curve(id.toStdString());
  QVariantList y, parts;
  for (float v : c.y) y.append(v);
  for (const auto &p : c.parts)
    parts.append(QVariantMap{{"id", text(p.id)}, {"name", text(p.name)}, {"value", text(p.text)}, {"from", p.from}, {"to", p.to}});
  return {{"y", y}, {"lo", c.lo}, {"hi", c.hi}, {"parts", parts}, {"tint", text(rig_.tintOf(id.toStdString()))}};
}

// ---------------------------------------------------------------- the board
QVariantList Module::nodes() {
  QVariantList r;
  for (const rig::Node &n : rig_.nodes())
    r.append(QVariantMap{{"id", text(n.id)}, {"title", text(n.title)}, {"sub", text(n.sub)}, {"tint", text(n.tint)},
                         {"curve", text(n.curve)}, {"in", n.in}, {"out", n.out}, {"depth", n.depth}, {"jack", n.jack}});
  return r;
}
QVariantList Module::cables() {
  QVariantList r;
  for (const rig::Cable &c : rig_.cables())
    r.append(QVariantMap{{"id", text(c.id)}, {"from", text(c.from)}, {"to", text(c.to)}, {"tint", text(c.tint)}});
  return r;
}
QVariantList Module::kinds(bool all) {
  QVariantList r;
  for (const rig::Kind &k : rig::Rig::kinds())
    if (all || k.simple) r.append(QVariantMap{{"what", text(k.what)}, {"name", text(k.name)}, {"about", text(k.about)}, {"tint", text(k.tint)}});
  return r;
}
QVariantList Module::templates() {
  QVariantList r;
  for (const auto &t : templates::LIST) r.append(QVariantMap{{"name", t.name}, {"about", t.about}});
  return r;
}
QVariantList Module::basics(const QString &node) { return tiles(rig_.basics(node.toStdString())); }
QVariantList Module::ports(const QString &id, bool cable) { return tiles(rig_.ports(id.toStdString(), cable)); }
QString Module::nodeTitle(const QString &id) { return id.isEmpty() ? QString() : text(rig_.nodeTitle(id.toStdString())); }
QString Module::about(const QString &id) { return text(rig_.about(id.toStdString())); }

bool Module::did(const rig::Edits &edits) {
  if (!rig_.problem().empty()) {
    emit message(text(rig_.problem()));
    return false;
  }
  changed(edits);
  if (edits.empty()) rev_++, emit rigChanged();  // only on the board: the module doesn't know about it
  return true;
}
QString Module::add(const QString &what) { return did(rig_.add(what.toStdString())) ? text(rig_.newNode()) : QString(); }
void Module::removeNode(const QString &id) { did(rig_.remove(id.toStdString())); }
bool Module::plug(const QString &from, const QString &to) { return did(rig_.connect(from.toStdString(), to.toStdString())); }
void Module::cut(const QString &cable) { did(rig_.cut(cable.toStdString())); }

void Module::startTemplate(const QString &name) {
  if (template_) return;
  sendEdits(true);
  editCount_++;
  template_ = true;
  ask("POST /api/patch/start?brief=1&t=" + QUrl::toPercentEncoding(name), [this](int status, const QByteArray &) {
    if (status != 200) {
      template_ = false;
      return emit message(status == 403 || status == 404 ? tr("Templates need firmware 3.55 or newer on the module") : tr("Not possible now"));
    }
    rig_.setLoose({});
    setPlaces({});
    readPatch();
  });
}

QVariantMap Module::places() const { return QSettings().value(placesKey(active_)).toMap(); }
void Module::setPlaces(const QVariantMap &p) {
  if (p.isEmpty()) QSettings().remove(placesKey(active_));
  else QSettings().setValue(placesKey(active_), p);
}

// ---------------------------------------------------------------- the sequencers
QVariantList Module::steps(int q, int bank) {
  QVariantList r;
  for (const rig::Step &s : rig_.steps(q, bank))
    r.append(QVariantMap{{"note", s.note}, {"name", s.note ? midiName(s.note) : QString()}, {"vel", s.vel}, {"tied", s.tied}});
  return r;
}
bool Module::bankEmpty(int q, int bank) { return rig_.bankEmpty(q, bank); }
bool Module::heard(int q) { return rig_.heard(q); }
QString Module::stepsKey(int q, int bank) { return text(rig::Rig::stepsKey(q, bank)); }
void Module::setStep(int q, int bank, int step, int note, int vel) { changed(rig_.setStep(q, bank, step, note, vel)); }
void Module::copyBank(int q, int bank) {
  rig_.copyBank(q, bank);
  emit message(tr("Copied bank %1").arg(bank + 1));
}
void Module::pasteBank(int q, int bank) {
  if (rig_.canPaste()) changed(rig_.pasteBank(q, bank));
  else emit message(tr("Copy a bank first"));
}
void Module::clearBank(int q, int bank) { changed(rig_.clearBank(q, bank)); }
void Module::playBank(int q, int bank) { act("POST /api/seqbank?s=" + QByteArray::number(q + 1) + "&b=" + QByteArray::number(bank + 1)); }

// ---------------------------------------------------------------- the patch bay
// The module sends one line per place: "S:My bass" is a saved patch, "P:Round Bass" a built-in one
void Module::setBay(const QByteArray &lines) {
  bay_.clear();
  std::vector<std::string> names;
  for (const QByteArray &l : lines.split('\n')) {
    if (l.size() < 3 || l[1] != ':') continue;
    bay_.append(QVariantMap{{"name", QString::fromUtf8(l.mid(2))}, {"preset", l[0] == 'P'}});
    names.push_back(l.mid(2).toStdString());
  }
  rig_.setBay(names);
  rev_++;
  emit bayChanged();
  emit rigChanged();
}
void Module::readBay() {
  ask("GET /api/setlist", [this](int status, const QByteArray &body) {
    if (status == 200) setBay(body);
  });
  ask("GET /api/rules", [this](int status, const QByteArray &body) {
    if (status != 200) return;
    int i = 0;
    for (const QByteArray &l : body.split('\n')) rig_.loadRule(i++, l.toStdString());
    rev_++;
    emit rigChanged();
  });
}
static QByteArray patchArgs(const QString &name, bool preset) {
  return QByteArray("&preset=") + (preset ? "1" : "0") + "&name=" + QUrl::toPercentEncoding(name);
}
void Module::bayPut(int place, const QVariantMap &p) {
  ask("POST /api/setlist/edit?at=" + QByteArray::number(place) + patchArgs(p["name"].toString(), p["preset"].toInt() >= 0),
      [this](int status, const QByteArray &body) {
        if (status == 200) return setBay(body);
        emit message(status == 403 ? tr("This needs firmware 3.52 or newer on the module") : tr("The module didn't take that"));
      });
}
void Module::bayRemove(int place) {
  ask("POST /api/setlist/edit?remove=1&at=" + QByteArray::number(place), [this](int status, const QByteArray &body) {
    if (status == 200) setBay(body);
  });
}
void Module::bayLoad(int place) {
  const QVariantMap want = bay_.value(place).toMap();
  for (const QVariant &v : patches_) {
    const QVariantMap p = v.toMap();
    if (p["name"] == want["name"] && (p["preset"].toInt() >= 0) == want["preset"].toBool()) return loadPatch(p);
  }
  emit message(tr("%1 is not in the module any more").arg(want["name"].toString()));
}
void Module::bayStep(int dir) {
  ask("POST /api/setlist/step?d=" + QByteArray::number(dir), [this](int status, const QByteArray &) {
    if (status != 200) return emit message(tr("Not possible now"));
    // the module loads it a moment later
    QTimer::singleShot(400, this, [this] {
      ask("GET /api/patches", [this](int status, const QByteArray &body) {
        if (status == 200) setPatches(body);
      });
      readPatch();
    });
  });
}

// ---------------------------------------------------------------- the tuning tools
void Module::openTool(int n) {
  tool_ = {{"tool", n}, {"title", ""}, {"w", 320}, {"h", 0}, {"texts", QVariantList()}, {"lines", QVariantList()}};
  toolWait_ = 8;
  emit toolChanged();
  ask("POST /api/tool?open=" + QByteArray::number(n), [this](int status, const QByteArray &body) {
    if (status == 200) return askTool();
    tool_.clear(), toolPoll_.stop();
    emit toolChanged();
    emit message(status == 403 ? tr("The tools need firmware 3.52 or newer on the module") : body.isEmpty() ? tr("Not possible now") : QString::fromUtf8(body));
  });
  toolPoll_.start();
}
void Module::closeTool() {
  if (tool_.isEmpty()) return;
  tool_.clear();
  toolPoll_.stop();
  emit toolChanged();
  ask("POST /api/tool?close=1");
}
void Module::useTool(const QString &line, int dir) {
  ask("POST /api/tool?line=" + QUrl::toPercentEncoding(line) + (dir ? "&d=" + QByteArray::number(dir) : QByteArray()));
}
void Module::askTool() {
  if (tool_.isEmpty() || !queue_.isEmpty()) return;
  ask("GET /api/tool", [this](int status, const QByteArray &body) {
    const QVariantMap m = QJsonDocument::fromJson(body).object().toVariantMap();
    if (tool_.isEmpty() || status != 200 || m.isEmpty()) return;
    if (m["tool"].toInt()) {
      toolWait_ = 0;
      if (m == tool_) return;
      tool_ = m;
    } else {
      if (toolWait_-- > 0) return;
      tool_.clear();  // somebody closed it on the module
      toolPoll_.stop();
    }
    emit toolChanged();
  });
}

// ---------------------------------------------------------------- buttons
void Module::run(bool on) { act(on ? "POST /api/run?on=1" : "POST /api/run?on=0"); }
void Module::keepInTune(int osc) { act("POST /api/set?ch=" + QByteArray::number(osc) + "&mode=hold&lock=1"); }
void Module::letDrift(int osc) { act("POST /api/set?ch=" + QByteArray::number(osc) + "&mode=free"); }

// 261.6 Hz -> "C4"
QString Module::noteName(double hz) {
  if (!(hz > 0)) return QStringLiteral("-");
  const int midi = int(std::lround(69 + 12 * std::log2(hz / 440.0)));
  if (midi < 0) return QStringLiteral("-");
  return midiName(midi);
}
QString Module::midiName(int midi) {
  static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return QString::fromLatin1(N[midi % 12]) + QString::number(midi / 12 - 1);
}

// ---------------------------------------------------------------- the sounds of the SD card
void Module::readSounds() {
  ask("GET /api/samples", [this](int status, const QByteArray &body) {
    if (status == 403) return emit message(tr("Sounds need firmware 3.56 or newer on the module"));
    if (status != 200) return;
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (!o["sd"].toBool()) emit message(tr("There is no SD card in the module"));
    std::vector<std::string> files, states;
    sounds_.clear();
    for (const QJsonValue &f : o["files"].toArray()) sounds_ << f["name"].toString(), files.push_back(sounds_.last().toStdString());
    for (const QJsonValue &p : o["pads"].toArray()) states.push_back(p.toString().toStdString());
    rig_.setSounds(files, states);
    rev_++;
    emit rigChanged();
  });
}

void Module::playSound(int pad) {
  sendEdits(true);  // the sound you just chose
  act("POST /api/samples/play?pad=" + QByteArray::number(pad + 1));
}

void Module::setSending(bool on) {
  sending_ = on;
  emit sendingChanged();
}

void Module::addSound(const QUrl &url, int pad) {
  if (sending_) return;
  if (pad < 0) pad = rig_.freePad();
  if (pad < 0) return emit message(tr("All 8 places are in use. Empty one first"));
  // On Android this is not a path but "content://...": Qt can open that too
  const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return emit message(tr("Could not open that file"));
  const QByteArray all = f.read(40 * 1024 * 1024);
  std::string name = patchio::cleanName(QFileInfo(path).completeBaseName().toStdString());
  if (name.empty()) name = "sound";
  // "kick" is on the card already? Then this one is "kick 2"
  QString fit;
  for (int n = 1; fit.isEmpty() || sounds_.contains(fit, Qt::CaseInsensitive); n++) {
    const std::string tail = n > 1 ? " " + std::to_string(n) : "";
    fit = text(patchio::cleanName(name.substr(0, patch::SAMPLE_NAME_MAX - 1 - tail.size()) + tail));
  }
  const Sound wav = readWav(reinterpret_cast<const uint8_t *>(all.constData()), size_t(all.size()));
  setSending(true);
  if (wav.rate || !decode_) return sendSound(fit, wav, pad);
  decode_(all, [this, fit, pad](const Sound &s) { sendSound(fit, s, pad); });
}

void Module::sendSound(const QString &name, const Sound &sound, int pad) {
  const std::string wav = toCard(sound);
  if (wav.empty()) return setSending(false), emit message(sound.rate ? tr("There is no sound in that file") : tr("The phone can't read that file"));
  link_->upload(wifi_["ip"].toString(), name, QByteArray::fromStdString(wav), [this, name, pad](int status, const QByteArray &body) {
    setSending(false);
    if (!status) return emit message(tr("Sounds go over WiFi. Put the phone and the module on the same network"));
    if (status != 200) return emit message(body.isEmpty() ? tr("The module didn't take it") : QString::fromUtf8(body));
    did(rig_.putSound(pad, name.toStdString()));
    emit message(tr("%1 is on the card").arg(name));
    readSounds();
  });
}

void Module::readLog(qint64 from, std::function<void(int, const QByteArray &)> done) {
  ask("GET /api/log?from=" + QByteArray::number(from), std::move(done));
}
