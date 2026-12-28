// History.h - the memory of this app: everything the module logs, in a database on the phone.
//
//   module: a record every 15 s in its own flash memory, for about two weeks
//   app:    asks for what it doesn't have yet (GET /api/log, logpart.h), a line per minute, and keeps it all
//
// So the phone doesn't have to be there all the time: next time it goes on where it stopped. And the graphs
// also work when the module is off.
//
// The database is SQLite: one file, no server. t = the minute, in unix time (UTC).
#pragma once
#include <QObject>
#include <QSqlDatabase>
#include <QTimer>
#include <QVariantMap>

class Module;

class History : public QObject {
  Q_OBJECT
  Q_PROPERTY(int rev READ rev NOTIFY changed)        // counts the changes, so the page draws again
  Q_PROPERTY(int minutes READ minutes NOTIFY changed)  // how many are stored
  Q_PROPERTY(bool busy READ busy NOTIFY changed)     // copying: there is more to get
  Q_PROPERTY(double part READ part NOTIFY changed)   // how far, 0..1
  Q_PROPERTY(qint64 last READ last NOTIFY changed)   // the newest minute, 0 = nothing yet

 public:
  // file = where the database is, ":memory:" for a test
  History(Module *module, const QString &file, QObject *parent = nullptr);
  ~History() override;

  int rev() const { return rev_; }
  int minutes() const { return minutes_; }
  bool busy() const { return busy_; }
  double part() const { return part_; }
  qint64 last() const { return last_; }

  // The last `seconds` of the log (0 = all of it) in at most `points` pieces:
  // {from, to, temp, rh, drift1, drift2}, each of those {v: [number or null], lo, hi}
  Q_INVOKABLE QVariantMap series(int seconds, int points) const;

  // The lines of one answer into the database. false = that is no log. next = where to go on
  bool store(const QByteArray &lines, qint64 &next, bool &more);

 signals:
  void changed();

 private:
  void sync();
  void count();

  Module *module_;
  QSqlDatabase db_;
  QTimer again_;
  int rev_ = 0, minutes_ = 0;
  bool busy_ = false, asking_ = false;
  double part_ = 1;
  qint64 last_ = 0, first_ = 0;
};
