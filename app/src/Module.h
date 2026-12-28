// Module.h - the SynthPatch as the pages (qml/*.qml) see it: its live values, and a function for
// everything you can do with it. Underneath, each of those becomes one question to the module:
//
//   module.run(true)   ->   "12 POST /api/run?on=1"   ->   "12 200 2" + "ok"
//
// One question at a time: the next one goes out when the answer is in. The live values are asked for
// once per second, but only when nothing else is waiting, so a button always goes first.
//
// Qt lesson: when a Q_PROPERTY's NOTIFY signal fires, every QML expression that uses the property is
// worked out again by itself.
#pragma once
#include <QList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "Link.h"
#include "answers.h"

class Module : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool ready READ ready NOTIFY linkChanged)         // connected and the code was right
  Q_PROPERTY(bool needCode READ needCode NOTIFY linkChanged)   // connected, waiting for the code
  Q_PROPERTY(QString linkText READ linkText NOTIFY linkChanged)
  Q_PROPERTY(QVariantMap live READ live NOTIFY liveChanged)    // the answer of /api/status
  Q_PROPERTY(QVariantList temps READ temps NOTIFY liveChanged)  // the last 10 minutes, one per 5 s
  Q_PROPERTY(QVariantList hums READ hums NOTIFY liveChanged)
  Q_PROPERTY(QVariantList patches READ patches NOTIFY patchesChanged)  // [{name, cat, preset, on}]
  Q_PROPERTY(QString active READ active NOTIFY patchesChanged)

 public:
  explicit Module(Link *link, QObject *parent = nullptr);

  bool ready() const { return ready_; }
  bool needCode() const { return needCode_; }
  QString linkText() const { return linkText_; }
  QVariantMap live() const { return live_; }
  QVariantList temps() const { return temps_; }
  QVariantList hums() const { return hums_; }
  QVariantList patches() const { return patches_; }
  QString active() const { return active_; }

  Q_INVOKABLE void enterCode(const QString &code);
  Q_INVOKABLE void run(bool on);
  Q_INVOKABLE void mute(int cv);          // 1..8, on and off in turns
  Q_INVOKABLE void keepInTune(int osc);   // 0, 1: remember the pitch of now and hold it
  Q_INVOKABLE void letDrift(int osc);
  Q_INVOKABLE void loadPatch(const QVariantMap &patch);
  Q_INVOKABLE static QString noteName(double hz);

 signals:
  void linkChanged();
  void liveChanged();
  void patchesChanged();
  void message(const QString &text);  // shown for a moment at the bottom

 private:
  using Done = std::function<void(int status, const QByteArray &body)>;
  struct Question {
    QByteArray text;
    Done done;
  };
  void ask(const QByteArray &text, Done done = {});
  void act(const QByteArray &text);  // a button: show it when it fails, then fetch the new values
  void next();
  void tryCode(const QString &code, bool typed);
  void askLive();
  void askPatches();
  void setPatches(const QByteArray &json);
  void rebuild();
  void drop();  // forget everything that belongs to the lost connection

  Link *link_;
  AnswerReader reader_;
  QList<Question> queue_;  // the first one is on its way when busy_
  bool busy_ = false;
  int id_ = 0;
  QTimer poll_, timeout_;
  bool open_ = false, ready_ = false, needCode_ = false;
  QString linkText_, active_;
  QVariantMap live_;
  QVariantList temps_, hums_, saved_, presets_, patches_;
  qint64 lastTrend_ = 0;
};
