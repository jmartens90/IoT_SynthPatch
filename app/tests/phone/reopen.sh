#!/bin/sh
# Does the app come back after you left it? Runs on a virtual phone (GitHub, app.yml) or on a phone over adb:
#   sh app/tests/phone/reopen.sh app.apk
# Every time it must show a page again, not an empty white screen. The pictures land in ./phone.
APP=be.jokke.synthpatch
HERE=$(dirname "$0")
mkdir -p phone
bad=0

open_app() { adb shell monkey -p $APP -c android.intent.category.LAUNCHER 1 > /dev/null 2>&1; }
home() { adb shell input keyevent KEYCODE_HOME; }
look() {  # $1 = name of the step, $2 = seconds to wait
  sleep "$2"
  adb exec-out screencap > phone/raw
  adb exec-out screencap -p > "phone/$1.png"
  front=$(adb shell dumpsys window | grep -m1 mCurrentFocus)
  if echo "$front" | grep -q $APP && python3 "$HERE/drawn.py" phone/raw; then echo "ok    $1"
  else echo "WRONG $1 $front"; bad=1; fi
  rm -f phone/raw
}

adb install -r "$1"
for p in BLUETOOTH_SCAN BLUETOOTH_CONNECT; do adb shell pm grant $APP android.permission.$p; done
adb logcat -c

open_app; look 1-first-start 25
home; sleep 5; open_app; look 2-back-after-5-s 8
home; sleep 60; open_app; look 3-back-after-a-minute 8
adb shell input keyevent KEYCODE_BACK; sleep 5; open_app; look 4-after-the-back-button 12

# Android may throw away the screen of an app you left, and keep its process. This makes it do that always
adb shell settings put global always_finish_activities 1
home; sleep 5; open_app; look 5-screen-thrown-away 15
home; sleep 20; open_app; look 6-screen-thrown-away-again 15
adb shell settings put global always_finish_activities 0

home; sleep 3; adb shell am kill $APP; sleep 2; open_app; look 7-process-thrown-away 15
adb shell cmd uimode night yes; look 8-dark-while-open 8
home; sleep 2; adb shell cmd uimode night no; sleep 2; open_app; look 9-light-while-away 12

adb logcat -d > phone/log.txt
grep -E "ShackActivity|ANR in|FATAL EXCEPTION|Fatal signal" phone/log.txt | head -40
exit $bad
