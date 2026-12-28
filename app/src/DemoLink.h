// DemoLink.h - a pretend module inside the app (start with --demo; the code is 123456).
// It reads the questions with the firmware's own bleproto.h, so the app is tried against the real rules.
#pragma once
#include <QElapsedTimer>
#include <QMap>
#include <QStringList>
#include <QUrlQuery>

#include "Link.h"
#include "bleproto.h"
#include "patch.h"
#include "switcher.h"

class DemoLink : public Link {
  Q_OBJECT
 public:
  explicit DemoLink(QObject *parent = nullptr, bool code = true);
  void start() override;
  void send(const QByteArray &bytes) override;
  void sendSecret(const QByteArray &bytes) override;
  void upload(const QString &address, const QString &name, const QByteArray &wav, Uploaded done) override;
  bool needsCode() const override { return code_; }

 private:
  QByteArray handle(const bleproto::Request &r, int &status);
  QByteArray statusJson() const;
  QByteArray patchesJson() const;
  QByteArray logPart(uint32_t from) const;
  QByteArray tool(const bleproto::Request &r, const QUrlQuery &q);

  void answer(const QByteArray &bytes, bool secret);

  const bool code_;                    // false = like over WiFi
  QStringList nets_{"Home"};
  QElapsedTimer scan_;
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
  QStringList sounds_{"kick", "snare", "hihat closed", "hihat open", "clap", "tom", "rim", "vinyl crackle"};
  QStringList bay_{"S:My bass", "P:Vinyl Pad", "P:Key Runner"};
  switcher::Rule rules_[switcher::RULES];
  int bank_[2] = {1, 1};
  int tool_ = 0;           // the open tuning tool, 0 = none
  QStringList toolLine_;
  QMap<QString, std::string> saved_;   // name -> the patch as text
};
