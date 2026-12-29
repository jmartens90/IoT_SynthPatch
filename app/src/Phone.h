// What the app asks from Android itself, see android/src/.../ShackActivity.java. Does nothing on a PC.
#pragma once
#include <QGuiApplication>
#include <QObject>
#include <QQuickWindow>
#include <atomic>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

class Phone : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;

  // The back button on a page: put the app away, without closing it
  Q_INVOKABLE void toBackground() { call("toBackground"); }

  // Tell Android when there is a picture after the app came to the front. If that never comes, Android
  // starts the app again.
  void watch(QQuickWindow *w) {
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this, w](Qt::ApplicationState s) {
      if (s != Qt::ApplicationActive) return;
      waiting_ = true;
      w->update();  // draw, also when nothing changed
    });
    // frameSwapped comes from the drawing thread, so waiting_ is atomic: two threads use it
    connect(w, &QQuickWindow::frameSwapped, this, [this] {
      if (waiting_.exchange(false)) call("pictureShown");
    }, Qt::DirectConnection);
  }

 private:
  std::atomic<bool> waiting_{true};

  static void call([[maybe_unused]] const char *name) {
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>("be/jokke/synthpatch/ShackActivity", name, "()V");
#endif
  }
};
