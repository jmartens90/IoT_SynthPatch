// Has nothing to see. It runs in its own small process (android:process in CMakeLists.txt), makes sure
// that the old process of the app is gone, and opens the app again.
package be.jokke.synthpatch;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;

public class RestartActivity extends Activity
{
    static final String OLD = "old";

    @Override
    protected void onCreate(Bundle state)
    {
        super.onCreate(state);
        final int old = getIntent().getIntExtra(OLD, 0);
        if (old > 0) Process.killProcess(old);  // only works for processes of this same app
        startActivity(new Intent(this, ShackActivity.class)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
        finish();
        Runtime.getRuntime().exit(0);
    }
}
