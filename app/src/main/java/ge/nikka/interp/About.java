package ge.nikka.interp;

import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

public final class About extends Page {
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout body = content(580);
        LinearLayout bar = row();
        TextView top = type("About", 28, INK, true);
        top.setAccessibilityHeading(true);
        bar.addView(top, new LinearLayout.LayoutParams(0, -2, 1));
        TextView back = action("Back", false);
        back.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { finish(); }
        });
        bar.addView(back);
        body.addView(bar);
        gap(body, 24);

        LinearLayout app = row();
        ImageView mark = new ImageView(this);
        mark.setImageResource(R.mipmap.app_icon);
        app.addView(mark, dp(60), dp(60));
        LinearLayout name = column();
        name.setPadding(dp(14), 0, 0, 0);
        name.addView(type("FrameGenAndroid", 22, INK, true));
        String version;
        try {
            version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
        name.addView(type("Version " + version + "  ·  NikkaGames", 14, MUTED, false));
        app.addView(name);
        body.addView(app);
        gap(body, 12);
        body.addView(type("GPU frame interpolation for games and apps on rooted Android devices.", 15, MUTED, false));

        gap(body, 22);
        LinearLayout project = card(body, "Project");
        link(project, "Source code", "NikkaGames/FrameGenAndroid", "https://github.com/NikkaGames/FrameGenAndroid");
        rule(project);
        link(project, "GitHub profile", "@NikkaGames", "https://github.com/NikkaGames");
        gap(body, 20);
        LinearLayout social = card(body, "Socials");
        link(social, "Telegram", "@NikkaGameS", "https://t.me/NikkaGameS");
        rule(social);
        link(social, "Telegram channel", "@NikkaGamesOfficial", "https://t.me/NikkaGamesOfficial");
        rule(social);
        link(social, "Instagram", "@pmicdxe", "https://www.instagram.com/pmicdxe");
        rule(social);
        link(social, "Facebook", "sunflower.thrust", "https://www.facebook.com/sunflower.thrust");
    }

    private void link(LinearLayout group, String title, String handle, final String url) {
        LinearLayout line = row();
        line.setMinimumHeight(dp(60));
        line.setBackground(press(CARD, 10));
        group.addView(line);
        LinearLayout label = column();
        label.setPadding(0, dp(6), dp(8), dp(6));
        label.addView(type(title, 15, INK, true));
        label.addView(type(handle, 13, MUTED, false));
        line.addView(label, new LinearLayout.LayoutParams(0, -2, 1));
        TextView arrow = type("↗", 20, MINT, false);
        arrow.setGravity(Gravity.CENTER);
        arrow.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        line.addView(arrow, dp(26), -2);
        line.setContentDescription(title + ", " + handle);
        line.setFocusable(true);
        line.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                } catch (ActivityNotFoundException missing) {
                    Toast.makeText(About.this, "No app can open this link.", Toast.LENGTH_SHORT).show();
                }
            }
        });
    }

    @Override public void finish() {
        super.finish();
        overridePendingTransition(android.R.anim.fade_in, R.anim.page_out);
    }
}
