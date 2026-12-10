package ge.nikka.interp;

import android.content.pm.PackageManager;

final class Target {
    private Target() {}

    static String name(String pkg) {
        if (pkg == null) return RootSide.GAME;
        // This identifier also travels as an argument to the root host.
        if (!pkg.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)*") || "ge.nikka.interp".equals(pkg))
            throw new IllegalArgumentException("Invalid target application");
        return pkg;
    }

    static String label(PackageManager pm, String pkg) {
        try {
            return pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString();
        } catch (PackageManager.NameNotFoundException missing) {
            return RootSide.GAME.equals(pkg) ? "Zenless Zone Zero" : pkg;
        }
    }
}
