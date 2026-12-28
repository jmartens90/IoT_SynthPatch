// DemoLink.h - a pretend module inside the app (start with --demo; the code is 123456).
// It reads the questions with the firmware's own bleproto.h, so the app is tried against the real rules.
#pragma once
#include <QElapsedTimer>
#include <QStringList>

#include "Link.h"
#include "bleproto.h"

class DemoLink : public Link {
  Q_OBJECT
 public:
  explicit DemoLink(QObject *parent = nullptr);
  void start() override;
  void send(const QByteArray &bytes) override;

 private:
  QByteArray handle(const bleproto::Request &r, int &status);
  QByteArray statusJson() const;
  QByteArray patchesJson() const;

  bleproto::LineReader reader_;
  bleproto::Lock lock_;
  QElapsedTimer clock_;
  bool running_ = true;
  int mutes_ = 0;
  bool hold_[2] = {true, false};
  double target_[2] = {261.6256, 130.8128};
  QString active_ = QStringLiteral("Vinyl Pad");
  QStringList saved_{QStringLiteral("Vinyl Pad"), QStringLiteral("My bass"), QStringLiteral("Slow strings")};
};
