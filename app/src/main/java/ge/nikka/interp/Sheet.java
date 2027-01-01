package ge.nikka.interp;

import android.app.Dialog;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.TextView;

final class Sheet extends Dialog {
    final LinearLayout body;

    Sheet(final MainActivity page, String title) {
        super(page);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        body = page.column();
        body.setBackground(page.shape(MainActivity.CARD, 22));
        body.setPadding(page.dp(20), page.dp(12), page.dp(20), page.dp(18));
        LinearLayout bar = page.row();
        TextView heading = page.type(title, 22, MainActivity.INK, true);
        heading.setAccessibilityHeading(true);
        bar.addView(heading, new LinearLayout.LayoutParams(0, -2, 1));
        TextView close = page.action("Close", false);
        close.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { dismiss(); }
        });
        bar.addView(close);
        body.addView(bar);
        setContentView(body);
        Window w = getWindow();
        w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        w.setGravity(Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        w.setWindowAnimations(R.style.SheetMotion);
        w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE |
                WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);
        WindowManager.LayoutParams a = w.getAttributes();
        a.width = Math.min(page.getResources().getDisplayMetrics().widthPixels, page.dp(580));
        a.height = -2;
        a.dimAmount = 0.55f;
        w.setAttributes(a);
        setCanceledOnTouchOutside(true);
    }
}
