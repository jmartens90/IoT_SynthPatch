#include "Module.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <cmath>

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
  ask("GET /api/status", [this](int status, const QByteArray &body) {
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (status != 200 || o.isEmpty()) return;  // keep the old values, the next second brings new ones
    live_ = o.toVariantMap();
    emit liveChanged();
  });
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
    setPatches(body);
    emit message(tr("Saved as %1").arg(clean));
  });
}

void Module::newPatch() {
  edits_.clear();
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
