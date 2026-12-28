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
#include <QElapsedTimer>
#include <QList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "Link.h"
#include "answers.h"
#include "rig.h"
#include "sound.h"

class Module : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool ready READ ready NOTIFY linkChanged)         // connected and the code was right
  Q_PROPERTY(bool needCode READ needCode NOTIFY linkChanged)   // connected, waiting for the code
  Q_PROPERTY(QString linkText READ linkText NOTIFY linkChanged)
  Q_PROPERTY(QVariantMap wifi READ wifi NOTIFY wifiChanged)    // {ssid, ip, saved: [], nets: [{title, sub}], busy}
  Q_PROPERTY(QVariantMap live READ live NOTIFY liveChanged)    // the answer of /api/status
  Q_PROPERTY(QVariantList patches READ patches NOTIFY patchesChanged)  // [{name, cat, preset, on}]
  Q_PROPERTY(QString active READ active NOTIFY patchesChanged)
  Q_PROPERTY(bool modified READ modified NOTIFY patchesChanged)  // changed since it was loaded or saved
  Q_PROPERTY(bool rigReady READ rigReady NOTIFY rigChanged)      // we have the settings of the patch
  Q_PROPERTY(QVariantList bay READ bay NOTIFY bayChanged)        // the patch bay: [{name, preset}]
  Q_PROPERTY(QVariantMap tool READ tool NOTIFY toolChanged)      // the open tuning tool (toolview.h), empty = none
  Q_PROPERTY(QVariantList walk READ walk NOTIFY walkChanged)     // the step that sequencer 1 and 2 play now, -1 = none
  Q_PROPERTY(bool canUndo READ canUndo NOTIFY rigChanged)
  Q_PROPERTY(bool sending READ sending NOTIFY sendingChanged)    // a sound is on its way to the card
  Q_PROPERTY(int rev READ rev NOTIFY rigChanged)                 // counts the changes: see tiles() below

 public:
  explicit Module(Link *link, QObject *parent = nullptr);

  bool ready() const { return ready_; }
  bool needCode() const { return needCode_; }
  QString linkText() const { return linkText_; }
  QVariantMap wifi() const { return wifi_; }
  QVariantMap live() const { return live_; }
  QVariantList patches() const { return patches_; }
  QString active() const { return active_; }
  bool modified() const { return modified_; }
  bool rigReady() const { return rigReady_; }
  QVariantList bay() const { return bay_; }
  QVariantMap tool() const { return tool_; }
  QVariantList walk() const { return {stepNow_[0], stepNow_[1]}; }
  int rev() const { return rev_; }
  bool canUndo() const { return !undo_.empty(); }

  Q_INVOKABLE void enterCode(const QString &code);
  Q_INVOKABLE void askWifi();            // which network the module is on, and which it knows
  Q_INVOKABLE void scanWifi();           // let it look around; the list comes a few seconds later
  Q_INVOKABLE void addWifi(const QString &ssid, const QString &password);
  Q_INVOKABLE void run(bool on);
  Q_INVOKABLE void keepInTune(int osc);   // 0, 1: remember the pitch of now and hold it
  Q_INVOKABLE void letDrift(int osc);
  Q_INVOKABLE void loadPatch(const QVariantMap &patch);
  Q_INVOKABLE static QString noteName(double hz);
  Q_INVOKABLE static QString midiName(int note);  // 60 -> "C4"

  // The patch as tiles: rig.h says what the ids are. QML doesn't know when the answer of a function
  // changes, so the pages write "synth.rev, synth.detail(id)": rev is a property, that it does follow.
  Q_INVOKABLE QVariantList grid(const QString &section);
  Q_INVOKABLE QVariantList detail(const QString &id);
  Q_INVOKABLE QString title(const QString &id);
  Q_INVOKABLE QVariantList choices(const QString &id);
  Q_INVOKABLE QVariantMap number(const QString &id);
  Q_INVOKABLE bool choose(const QString &id, int value);  // false = not possible, and a message says why
  Q_INVOKABLE void flip(const QString &id);
  Q_INVOKABLE void slide(const QString &id, double pos);
  Q_INVOKABLE void nudge(const QString &id, int steps);
  Q_INVOKABLE QVariantMap curve(const QString &id);     // {y, lo, hi, parts}, for Graph.qml

  // The board of the Build page: blocks and cables, see rig.h for their ids
  Q_INVOKABLE QVariantList nodes();                     // [{id, title, sub, tint, curve, in, out, depth, jack}]
  Q_INVOKABLE QVariantList cables();                    // [{id, from, to, tint}]
  Q_INVOKABLE static QVariantList kinds(bool all);      // [{what, name, about, tint}], what you can add
  Q_INVOKABLE static QVariantList templates();          // [{name, about}]
  Q_INVOKABLE QVariantList basics(const QString &node);
  Q_INVOKABLE QVariantList ports(const QString &id, bool cable);  // what the cables of a block do: rig.h
  Q_INVOKABLE QString nodeTitle(const QString &id);
  Q_INVOKABLE QString about(const QString &id);
  Q_INVOKABLE QString add(const QString &what);         // the id of the new block, "" = not possible
  Q_INVOKABLE void removeNode(const QString &id);
  Q_INVOKABLE bool plug(const QString &from, const QString &to);
  Q_INVOKABLE void cut(const QString &cable);
  Q_INVOKABLE void startTemplate(const QString &name);
  Q_INVOKABLE void undo();
  // Where the blocks are, per patch. Kept on the phone: {id: [x, y]}, 0..1
  Q_INVOKABLE QVariantMap places() const;
  Q_INVOKABLE void setPlaces(const QVariantMap &p);

  // The sounds of the SD card. pad = 0..7, or -1 for the first empty one
  Q_INVOKABLE void readSounds();
  Q_INVOKABLE void playSound(int pad);
  Q_INVOKABLE void addSound(const QUrl &file, int pad);  // a file of this phone: to the card, and on that pad
  bool sending() const { return sending_; }
  // Reads the kinds of files that sound.h can't. Without it only a WAV works
  using Decoder = std::function<void(const QByteArray &file, std::function<void(const Sound &)> done)>;
  void setDecoder(Decoder d) { decode_ = std::move(d); }

  // The log of the module, a piece at a time (History.h)
  void readLog(qint64 from, std::function<void(int status, const QByteArray &lines)> done);

  // The sequencers: q = 0 or 1, bank = 0..7
  Q_INVOKABLE QVariantList steps(int q, int bank);      // [{note, name, vel, tied}]
  Q_INVOKABLE bool bankEmpty(int q, int bank);
  Q_INVOKABLE bool heard(int q);
  Q_INVOKABLE static QString stepsKey(int q, int bank);
  Q_INVOKABLE void setStep(int q, int bank, int step, int note, int vel);
  Q_INVOKABLE void playBank(int q, int bank);           // from the next bar
  Q_INVOKABLE void copyBank(int q, int bank);
  Q_INVOKABLE void pasteBank(int q, int bank);
  Q_INVOKABLE void clearBank(int q, int bank);

  // The patch bay: the short list that Next and Previous walk through
  Q_INVOKABLE void readBay();                           // and the rules
  Q_INVOKABLE void bayPut(int place, const QVariantMap &patch);
  Q_INVOKABLE void bayRemove(int place);
  Q_INVOKABLE void bayLoad(int place);
  Q_INVOKABLE void bayStep(int dir);

  // The tuning tools of the module's own screen: 1 calibration, 2 piano sweep, 3 monitor, 4 and 5 drift tests
  Q_INVOKABLE void openTool(int n);
  Q_INVOKABLE void closeTool();
  Q_INVOKABLE void useTool(const QString &line, int dir);  // dir -1, 1 = turn, 0 = push

  Q_INVOKABLE void readPatch();                         // the settings of now, from the module
  Q_INVOKABLE void newPatch();
  Q_INVOKABLE void savePatch(const QString &name);
  Q_INVOKABLE bool isSaved(const QString &name) const;  // saving would replace this one

 signals:
  void linkChanged();
  void liveChanged();
  void wifiChanged();
  void wifiAdded();                   // the module has it and tries it now
  void patchesChanged();
  void rigChanged();
  void bayChanged();
  void toolChanged();
  void walkChanged();
  void sendingChanged();
  void message(const QString &text);  // shown for a moment at the bottom

 private:
  using Done = std::function<void(int status, const QByteArray &body)>;
  struct Question {
    QByteArray text;
    Done done;
    bool secret = false;
  };
  void ask(const QByteArray &text, Done done = {});
  void act(const QByteArray &text);  // a button: show it when it fails, then fetch the new values
  void next();
  void enter();                      // everything is fine: read what the pages show
  void tryCode(const QString &code, bool typed);
  void askLive();
  void askPatches();
  void setPatches(const QByteArray &json);
  void rebuild();
  void changed(const rig::Edits &edits);
  void syncWalk(qint64 readAt);      // the live values are in: count on from there
  void countAlong();
  void queueEdits(const rig::Edits &edits);
  void remember(const rig::Edits &edits);
  void forgetUndo();                 // another patch
  bool did(const rig::Edits &edits);  // a change on the board: false = not possible, and a message says why
  void sendEdits(bool all);
  void setRig(const QByteArray &json, const QByteArray &sequences);
  void askTool();
  void setBay(const QByteArray &lines);
  void sendSound(const QString &name, const Sound &sound, int pad);
  void setSending(bool on);
  void drop();  // forget everything that belongs to the lost connection

  Link *link_;
  AnswerReader reader_;
  QList<Question> queue_;  // the first one is on its way when busy_
  bool busy_ = false;
  int id_ = 0;
  QTimer poll_, timeout_;
  bool open_ = false, ready_ = false, needCode_ = false;
  QString linkText_, active_;
  QVariantMap live_, wifi_;
  int wifiTries_ = 0;                // so many times we still look if the scan is ready
  QVariantList saved_, presets_, patches_, bay_;
  QVariantMap tool_;
  QTimer toolPoll_;
  int toolWait_ = 0;  // so many answers may still say "no tool": the module opens it a moment later
  rig::Rig rig_;
  rig::Edits edits_;      // changed here, not sent yet. A slider gives many: only the last value of each goes out
  int editsOut_ = 0;      // questions with edits that wait for their answer
  // The sequencers walk on here between two answers of the module. pos = counts, with a fraction
  struct Walk {
    double pos = 0, rate = 0;  // rate = counts per ms, 0 = stands still
    qint64 at = 0;             // when it was there, on time_
    int sign = 1, steps = 1, dir = 0;
  };
  Walk walk_[2];
  int stepNow_[2] = {-1, -1};
  QElapsedTimer time_;
  QTimer count_;
  // Undo: what each change replaced. known_ is the patch as it was before the change
  struct Step {
    rig::Edits old;
    std::set<std::string> loose;
    qint64 when;
  };
  std::vector<Step> undo_;
  std::unordered_map<std::string, std::string> known_;
  std::set<std::string> knownLoose_;
  QString rigName_;        // of the patch in rig_
  bool template_ = false;  // the next patch we read is a template: Undo brings the old one back
  int editCount_ = 0, rev_ = 0;
  bool rigReady_ = false, modified_ = false;
  bool sending_ = false;
  QStringList sounds_;     // on the SD card
  Decoder decode_;
};
