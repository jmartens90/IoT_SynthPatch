#include "History.h"

#include <QDateTime>
#include <QSqlQuery>
#include <QUuid>
#include <algorithm>

#include "Module.h"

History::History(Module *module, const QString &file, QObject *parent) : QObject(parent), module_(module) {
  db_ = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
  db_.setDatabaseName(file);
  db_.open();
  QSqlQuery q(db_);
  // empty (NULL) = no value: no sensor, no sound, or notes were played
  q.exec("CREATE TABLE IF NOT EXISTS log (t INTEGER PRIMARY KEY, temp REAL, rh REAL, hz1 REAL, drift1 REAL, hz2 REAL, drift2 REAL)");
  q.exec("CREATE TABLE IF NOT EXISTS state (name TEXT PRIMARY KEY, value INTEGER)");
  count();
  again_.setSingleShot(true);
  connect(&again_, &QTimer::timeout, this, &History::sync);
  connect(module_, &Module::linkChanged, this, [this] {
    if (!module_->ready()) asking_ = false, busy_ = false, again_.stop(), emit changed();
    else if (!asking_ && !again_.isActive()) again_.start(1500);  // first what the pages need
  });
}

History::~History() {
  const QString name = db_.connectionName();
  db_.close();
  db_ = QSqlDatabase();  // removeDatabase wants that nobody uses it any more
  QSqlDatabase::removeDatabase(name);
}

void History::count() {
  QSqlQuery q("SELECT count(*), min(t), max(t) FROM log", db_);
  if (q.next()) minutes_ = q.value(0).toInt(), first_ = q.value(1).toLongLong(), last_ = q.value(2).toLongLong();
  rev_++;
}

void History::sync() {
  if (!module_->ready() || asking_) return;
  QSqlQuery q("SELECT value FROM state WHERE name = 'next'", db_);
  const qint64 from = q.next() ? q.value(0).toLongLong() : 0;
  asking_ = true;
  module_->readLog(from, [this, from](int status, const QByteArray &lines) {
    asking_ = false;
    qint64 next = from;
    bool more = false;
    if (status == 200 && store(lines, next, more)) {
      busy_ = more;
      const double now = double(QDateTime::currentSecsSinceEpoch());
      part_ = more && first_ && now > first_ ? std::clamp((next - first_) / (now - first_), 0.0, 1.0) : 1;
      emit changed();
      // the next piece soon, but leave room for a button you press; or else what is new in a minute
      again_.start(more ? 60 : 60000);
    } else {
      busy_ = false;
      emit changed();
      if (status != 403 && status != 404) again_.start(20000);  // those two = firmware before 3.56
    }
  });
}

bool History::store(const QByteArray &lines, qint64 &next, bool &more) {
  bool end = false;
  db_.transaction();  // all of it or nothing, and a lot faster than line by line
  QSqlQuery q(db_);
  q.prepare("INSERT OR REPLACE INTO log VALUES (?, ?, ?, ?, ?, ?, ?)");
  for (const QByteArray &line : lines.split('\n')) {
    const QList<QByteArray> f = line.split(',');
    if (f.size() == 2 && (f[0] == "more" || f[0] == "end")) {
      end = true, more = f[0] == "more", next = f[1].toLongLong();
    } else if (f.size() == 7 && f[0].toLongLong() > 0) {
      q.bindValue(0, f[0].toLongLong());
      for (int i = 1; i < 7; i++) q.bindValue(i, f[i].isEmpty() ? QVariant() : QVariant(f[i].toDouble() / 100));
      q.exec();
    }
  }
  if (!end) return db_.rollback(), false;  // cut off on the way
  q.prepare("INSERT OR REPLACE INTO state VALUES ('next', ?)");
  q.addBindValue(next);
  q.exec();
  const bool ok = db_.commit();
  count();
  return ok;
}

QVariantMap History::series(int seconds, int points) const {
  if (!last_) return {};
  const qint64 to = last_ + 60, from = seconds ? to - seconds : first_;
  const qint64 piece = std::max<qint64>(60, (to - from + points - 1) / std::max(1, points));
  const int n = int((to - from + piece - 1) / piece);
  QVariantMap r{{"from", from}, {"to", from + n * piece}};
  QSqlQuery q(db_);
  // The database does the work: one row per piece of the graph, with the average of its minutes
  q.prepare("SELECT (t - ?) / ? AS i, avg(temp), avg(rh), avg(drift1), avg(drift2) FROM log WHERE t >= ? AND t < ? GROUP BY i");
  for (qint64 v : {from, piece, from, to}) q.addBindValue(v);
  q.exec();
  QVariantList v[4];
  double lo[4], hi[4];
  for (int k = 0; k < 4; k++) lo[k] = 1e9, hi[k] = -1e9, v[k] = QVariantList(n, QVariant::fromValue(nullptr));
  while (q.next())
    for (int k = 0; k < 4; k++) {
      const QVariant x = q.value(k + 1);
      if (x.isNull()) continue;
      v[k][std::clamp(q.value(0).toInt(), 0, n - 1)] = x.toDouble();
      lo[k] = std::min(lo[k], x.toDouble()), hi[k] = std::max(hi[k], x.toDouble());
    }
  static const char *const NAMES[] = {"temp", "rh", "drift1", "drift2"};
  for (int k = 0; k < 4; k++) r[NAMES[k]] = QVariantMap{{"v", v[k]}, {"any", lo[k] <= hi[k]}, {"lo", lo[k]}, {"hi", hi[k]}};
  return r;
}
