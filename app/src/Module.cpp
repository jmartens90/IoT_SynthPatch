#include "Module.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <algorithm>
#include <cmath>

static constexpr int TREND_MS = 5000, TREND_POINTS = 120;

Module::Module(Link *link, QObject *parent) : QObject(parent), link_(link) {
  connect(link_, &Link::status, this, [this](const QString &t) {
    linkText_ = t;
    emit linkChanged();
  });
  connect(link_, &Link::opened, this, [this] {
    drop();
    open_ = true;
    const QString known = QSettings().value("code").toString();  // typed in an earlier time
    if (known.isEmpty()) needCode_ = true;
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
  timeout_.setSingleShot(true);
  timeout_.setInterval(12000);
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
  timeout_.start();
  link_->send(QByteArray::number(id_) + ' ' + queue_.first().text + '\n');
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
    ready_ = status == 200;
    needCode_ = !ready_;
    if (ready_) {
      QSettings().setValue("code", code);
      poll_.start();
      askLive();
      askPatches();
      readPatch();
    } else if (status == 429) {
      emit message(tr("Too many wrong codes. Wait a minute"));
    } else if (typed) {
      emit message(status == 403 ? tr("That is not the code") : tr("The module didn't answer"));
    }
    emit linkChanged();
  });
}

// ---------------------------------------------------------------- live values
void Module::askLive() {
  if (!ready_ || !queue_.isEmpty()) return;
  ask("GET /api/status", [this](int status, const QByteArray &body) {
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    if (status != 200 || o.isEmpty()) return;  // keep the old values, the next second brings new ones
    live_ = o.toVariantMap();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (o["sht"].toBool() && now - lastTrend_ >= TREND_MS) {
      lastTrend_ = now;
      temps_.append(o["temp"].toDouble());
      hums_.append(o["rh"].toDouble());
      if (temps_.size() > TREND_POINTS) temps_.removeFirst(), hums_.removeFirst();
    }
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
    if (then != editCount_) return readPatch();  // you changed something meanwhile: this is too old
    setRig(body);
  });
}

void Module::setRig(const QByteArray &json) {
  const QJsonObject o = QJsonDocument::fromJson(json).object(), v = o["values"].toObject();
  if (v.isEmpty()) return emit message(tr("Could not read the patch"));
  rig_.clear();
  for (auto it = v.begin(); it != v.end(); ++it)
    rig_.load(it.key().toStdString(), (it->isString() ? it->toString() : QString::number(it->toDouble(), 'g', 7)).toStdString());
  rig_.loaded();
  rigReady_ = true;
  rev_++;
  modified_ = o["modified"].toBool();
  emit rigChanged();
  emit patchesChanged();
}

void Module::changed(const rig::Edits &edits) {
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
      q += '&' + QByteArray::fromStdString(edits_[n].first) + '=' + QUrl::toPercentEncoding(QString::fromStdString(edits_[n].second));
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
                         {"sub", text(t.sub)}, {"on", t.on}, {"then", text(t.then)}});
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

// ---------------------------------------------------------------- buttons
void Module::run(bool on) { act(on ? "POST /api/run?on=1" : "POST /api/run?on=0"); }
void Module::keepInTune(int osc) { act("POST /api/set?ch=" + QByteArray::number(osc) + "&mode=hold&lock=1"); }
void Module::letDrift(int osc) { act("POST /api/set?ch=" + QByteArray::number(osc) + "&mode=free"); }

// 261.6 Hz -> "C4"
QString Module::noteName(double hz) {
  if (!(hz > 0)) return QStringLiteral("-");
  static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int midi = int(std::lround(69 + 12 * std::log2(hz / 440.0)));
  if (midi < 0) return QStringLiteral("-");
  return QString::fromLatin1(N[midi % 12]) + QString::number(midi / 12 - 1);
}
