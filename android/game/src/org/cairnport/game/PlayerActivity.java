package org.cairnport.game;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;
import com.unity3d.player.IUnityPermissionRequestSupport;
import com.unity3d.player.IUnityPlayerLifecycleEvents;
import com.unity3d.player.IUnityPlayerSupport;
import com.unity3d.player.PermissionRequest;
import com.unity3d.player.UnityPlayerForActivityOrService;

/** Shows Unity's player and passes on what Android tells an activity. In the launcher it runs with a Context that points Unity to the converted game. */
abstract class PlayerActivity extends Activity implements IUnityPlayerLifecycleEvents, IUnityPlayerSupport, IUnityPermissionRequestSupport {
    protected UnityPlayerForActivityOrService mUnityPlayer;             // the engine looks this field up by its name

    abstract String arguments();

    @Override protected void attachBaseContext(Context base) {
        try { base = (Context) Class.forName("org.cairnport.launcher.App").getMethod("gameContext", Context.class).invoke(null, base); }
        catch (ClassNotFoundException e) { /* the game as an app of its own */ }
        catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
        super.attachBaseContext(base);
    }
    @Override protected void onCreate(Bundle state) {
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        super.onCreate(state);
        String given = getIntent().getStringExtra("unity");
        getIntent().putExtra("unity", (given == null ? "" : given + " ") + arguments());
        mUnityPlayer = new UnityPlayerForActivityOrService(this, this);
        setContentView(mUnityPlayer.getFrameLayout());
        mUnityPlayer.getFrameLayout().requestFocus();
    }
    @Override public UnityPlayerForActivityOrService getUnityPlayerConnection() { return mUnityPlayer; }
    @Override public void onUnityPlayerUnloaded() { moveTaskToBack(true); }
    @Override public void onUnityPlayerQuitted() { }
    @Override public void requestPermissions(PermissionRequest r) { mUnityPlayer.addPermissionRequest(r); }
    @Override public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        super.onRequestPermissionsResult(code, names, results);
        mUnityPlayer.permissionResponse(this, code, names, results);
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); setIntent(i); mUnityPlayer.newIntent(i); }
    @Override protected void onStart() { super.onStart(); mUnityPlayer.onStart(); }
    @Override protected void onResume() { super.onResume(); mUnityPlayer.onResume(); }
    @Override protected void onPause() { super.onPause(); mUnityPlayer.onPause(); }
    @Override protected void onStop() { super.onStop(); mUnityPlayer.onStop(); }
    @Override protected void onDestroy() { mUnityPlayer.destroy(); super.onDestroy(); }
    @Override public void onConfigurationChanged(Configuration c) { super.onConfigurationChanged(c); mUnityPlayer.configurationChanged(c); }
    @Override public void onWindowFocusChanged(boolean has) { super.onWindowFocusChanged(has); mUnityPlayer.windowFocusChanged(has); }
    @Override public void onLowMemory() { super.onLowMemory(); mUnityPlayer.onTrimMemory(UnityPlayerForActivityOrService.MemoryUsage.Critical); }
    @Override public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        if (level == TRIM_MEMORY_RUNNING_MODERATE) mUnityPlayer.onTrimMemory(UnityPlayerForActivityOrService.MemoryUsage.Medium);
        if (level == TRIM_MEMORY_RUNNING_LOW) mUnityPlayer.onTrimMemory(UnityPlayerForActivityOrService.MemoryUsage.High);
        if (level == TRIM_MEMORY_RUNNING_CRITICAL) mUnityPlayer.onTrimMemory(UnityPlayerForActivityOrService.MemoryUsage.Critical);
    }

    // input that no view took
    @Override public boolean dispatchKeyEvent(KeyEvent e) { return e.getAction() == KeyEvent.ACTION_MULTIPLE ? mUnityPlayer.injectEvent(e) : super.dispatchKeyEvent(e); }
    @Override public boolean onKeyDown(int code, KeyEvent e) { return mUnityPlayer.getFrameLayout().onKeyDown(code, e); }
    @Override public boolean onKeyUp(int code, KeyEvent e) { return mUnityPlayer.getFrameLayout().onKeyUp(code, e); }
    @Override public boolean onTouchEvent(MotionEvent e) { return mUnityPlayer.getFrameLayout().onTouchEvent(e); }
    @Override public boolean onGenericMotionEvent(MotionEvent e) { return mUnityPlayer.getFrameLayout().onGenericMotionEvent(e); }
}
