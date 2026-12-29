// The Android side of the app. An "activity" is one screen of an app, and Qt draws everything in one.
//
// Why not just Qt's own QtActivity: with that one you got an empty white screen when you opened the app again
// after a while, until you closed it by force. Android closes apps you left when it needs the memory, and
// keeps a small note ("saved state") for when you come back. Qt 6.8.3 writes "already started" in that note,
// believes it in the new process, and then never starts. So this class
//   1. never reads that note: the app just starts                      (this was the white screen)
// and for two rarer cases, where the process is still there but the screen is not:
//   2. a new screen in a process where Qt already ran, which Qt can't do: start again in a fresh process
//   3. the app came back but drew nothing for some seconds: the same
// Starting again costs a few seconds. The module keeps the patch, so nothing is lost there.
package be.jokke.synthpatch;

import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.util.Log;

import org.qtproject.qt.android.bindings.QtActivity;

public class ShackActivity extends QtActivity
{
    private static final String TAG = "ShackActivity";
    private static final int PATIENCE = 5000;  // ms without a picture after coming back
    private static final int LAST_WAIT = 2000;  // ms Qt gets to stop by itself

    // static: these belong to the process, not to one screen
    private static boolean qtRan = false;
    private static volatile boolean everDrawn = false;  // volatile: Qt's drawing thread writes it
    private static volatile boolean drawn = false;
    private static ShackActivity now = null;

    private final Handler later = new Handler(Looper.getMainLooper());
    private final Runnable check = () -> {
        if (drawn) return;
        Log.w(TAG, "nothing drawn after coming back: starting again");
        startAgain();
    };

    @Override
    public void onCreate(Bundle state)
    {
        if (qtRan) {
            Log.w(TAG, "a new screen in an old process: starting again");
            startAgain();  // ends this process here
        }
        qtRan = true;
        now = this;
        super.onCreate(null);  // null: as if there is no note
    }

    @Override
    protected void onRestoreInstanceState(Bundle state)
    {
        // Empty on purpose, see 1. Qt's version sets "already started" here
    }

    @Override
    public void onResume()
    {
        drawn = false;
        super.onResume();
        // Not at the very first start: a slow phone may need longer, and starting again would not help
        if (everDrawn) later.postDelayed(check, PATIENCE);
    }

    @Override
    public void onPause()
    {
        later.removeCallbacks(check);
        super.onPause();
    }

    @Override
    public void onDestroy()
    {
        if (now == this) now = null;
        // Qt stops its threads in here, and that can wait forever. This thread doesn't.
        final Thread end = new Thread(() -> {
            try { Thread.sleep(LAST_WAIT); } catch (InterruptedException e) { }
            Process.killProcess(Process.myPid());
        });
        end.setDaemon(true);
        end.start();
        super.onDestroy();
    }

    // From C++ (Phone.h), on Qt's drawing thread: there is a picture on the screen
    public static void pictureShown()
    {
        if (!drawn) Log.i(TAG, "picture shown");
        drawn = true;
        everDrawn = true;
    }

    // From C++: the back button on a page. The app stays as it is, like with the home button
    public static void toBackground()
    {
        final ShackActivity a = now;
        if (a != null) a.runOnUiThread(() -> a.moveTaskToBack(true));
    }

    // A process can't start itself again after it stopped. RestartActivity lives in a process of its own:
    // it stops this one and then opens the app.
    private void startAgain()
    {
        startActivity(new Intent(this, RestartActivity.class)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK)
            .putExtra(RestartActivity.OLD, Process.myPid()));
        Process.killProcess(Process.myPid());
        System.exit(0);
    }
}
