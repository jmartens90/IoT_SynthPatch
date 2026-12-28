// DemoLink.h - a pretend module inside the app (start with --demo; the code is 123456).
// It reads the questions with the firmware's own bleproto.h, so the app is tried against the real rules.
#pragma once
#include <QElapsedTimer>
#include <QMap>

#include "Link.h"
#include "bleproto.h"
#include "patch.h"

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
  bool hold_[2] = {true, false};
  double target_[2] = {261.6256, 130.8128};
  QString active_ = QStringLiteral("Vinyl Pad");
  void loadText(const std::string &text);
  patch::Settings patch_;              // the same settings as in the module, with the same names (patchio.h)
  bool modified_ = false;
  QMap<QString, std::string> saved_;   // name -> the patch as text
};
