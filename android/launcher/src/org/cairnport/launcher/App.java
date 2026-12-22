package org.cairnport.launcher;

import android.app.Activity;
import android.app.AppComponentFactory;
import android.app.Application;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.res.loader.ResourcesLoader;
import android.content.res.loader.ResourcesProvider;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import dalvik.system.DexClassLoader;
import java.io.File;
import java.io.IOException;

/**
 * The converted game lives in this app's own folder, not in the app's package: nothing of it may be shipped, and Android lets nobody change an installed
 * package. Unity asks its Context for two things, the folder with the libraries and the package with the data; both answers are given here.
 */
public class App extends Application {
    static App self;

    @Override protected void attachBaseContext(Context base) { self = this; super.attachBaseContext(isGame() ? new GameContext(base) : base); }
    static boolean isGame() { return getProcessName().endsWith(":game"); }
    static File game(Context c) { return new File(c.getFilesDir(), "game"); }

    /** Everything made on this device: lib/ (the libraries), data.zip (laid out like an APK), unity.dex.
     *  game.dex holds our own activity; it is built on Unity's classes, so it is loaded together with them. */
    static final class GameContext extends ContextWrapper {
        private ApplicationInfo info;
        GameContext(Context base) {
            super(base);
            File data = new File(getPackageCodePath());                 // the engine reads its settings (boot.config) through Android's assets
            if (data.exists()) try (ParcelFileDescriptor f = ParcelFileDescriptor.open(data, ParcelFileDescriptor.MODE_READ_ONLY)) {
                ResourcesLoader l = new ResourcesLoader(); l.addProvider(ResourcesProvider.loadFromApk(f)); base.getResources().addLoaders(l);
            } catch (IOException e) { Log.w("Unity", "the game's assets cannot be opened", e); }
        }
        @Override public ApplicationInfo getApplicationInfo() {
            if (info == null) { info = new ApplicationInfo(super.getApplicationInfo()); info.nativeLibraryDir = game(getBaseContext()) + "/lib"; info.sourceDir = info.publicSourceDir = getPackageCodePath(); }
            return info;
        }
        @Override public String getPackageCodePath() { return game(getBaseContext()) + "/data.zip"; }
    }

    private static ClassLoader loader;
    static synchronized ClassLoader loader() {
        if (loader == null) { File g = game(self.getBaseContext()); loader = new DexClassLoader(g + "/unity.dex:" + g + "/game.dex", null, g + "/lib", App.class.getClassLoader()); }
        return loader;
    }

    /** Android looks for the game's activity in this app's package; it is in game.dex. */
    public static class Factory extends AppComponentFactory {
        @Override public Activity instantiateActivity(ClassLoader cl, String name, Intent intent) throws InstantiationException, IllegalAccessException, ClassNotFoundException {
            return super.instantiateActivity(name.startsWith("org.cairnport.game.") ? loader() : cl, name, intent);
        }
    }

    /** For the game's activity, which cannot see this class when it is compiled. */
    public static Context gameContext(Context base) { return new GameContext(base); }
}
