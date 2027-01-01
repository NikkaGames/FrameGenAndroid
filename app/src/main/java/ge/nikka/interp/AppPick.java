package ge.nikka.interp;

import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.util.LruCache;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import java.text.Collator;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.Locale;

final class AppPick extends BaseAdapter {
    private static final class Entry {
        final String label, pkg, search;
        final ResolveInfo info;
        Entry(ResolveInfo info, PackageManager pm) {
            this.info = info;
            pkg = info.activityInfo.packageName;
            label = info.activityInfo.applicationInfo.loadLabel(pm).toString();
            search = (label + " " + pkg).toLowerCase(Locale.ROOT);
        }
    }

    private static final class Row {
        ImageView icon;
        TextView label, pkg, tick;
    }

    private final MainActivity page;
    private final String selected;
    private final PackageManager pm;
    private final Sheet sheet;
    private final LruCache<String, Drawable> icons = new LruCache<String, Drawable>(32);
    private final ArrayList<Entry> all = new ArrayList<Entry>(), shown = new ArrayList<Entry>();
    private EditText search;
    private TextView empty;
    private boolean loaded;

    AppPick(MainActivity page, String selected) {
        this.page = page;
        this.selected = selected;
        pm = page.getPackageManager();
        sheet = new Sheet(page, "Choose an app");
    }

    void open() {
        TextView note = page.type("App support outside Zenless Zone Zero is experimental.", 14, MainActivity.MUTED, false);
        note.setPadding(0, page.dp(4), 0, page.dp(10));
        sheet.body.addView(note);
        search = new EditText(page);
        search.setSingleLine(true);
        search.setTextSize(15);
        search.setTextColor(MainActivity.INK);
        search.setHintTextColor(MainActivity.MUTED);
        search.setHint("Search apps");
        search.setBackground(page.shape(MainActivity.BG, 12));
        search.setPadding(page.dp(14), 0, page.dp(14), 0);
        search.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
        sheet.body.addView(search, -1, page.dp(46));
        final ListView list = new ListView(page);
        list.setDivider(null);
        list.setAdapter(this);
        empty = page.type("Loading apps…", 15, MainActivity.MUTED, false);
        empty.setGravity(Gravity.CENTER);
        sheet.body.addView(empty, new LinearLayout.LayoutParams(-1, 0, 1));
        sheet.body.addView(list, new LinearLayout.LayoutParams(-1, 0, 1));
        list.setEmptyView(empty);
        list.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            public void onItemClick(AdapterView<?> parent, View v, int pos, long id) {
                page.select(shown.get(pos).pkg);
                sheet.dismiss();
            }
        });
        search.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) { filter(); }
            public void afterTextChanged(Editable s) {}
        });
        sheet.body.setFocusableInTouchMode(true);
        sheet.show();
        int h = page.getResources().getDisplayMetrics().heightPixels;
        sheet.getWindow().setLayout(Math.min(page.dp(580), page.getResources().getDisplayMetrics().widthPixels),
                Math.min(page.dp(630), (int)(h * 0.87f)));
        new Thread(new Runnable() {
            public void run() {
                Intent query = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
                final ArrayList<Entry> found = new ArrayList<Entry>();
                HashSet<String> seen = new HashSet<String>();
                for (ResolveInfo r : pm.queryIntentActivities(query, 0)) {
                    String pkg = r.activityInfo.packageName;
                    if (!pkg.equals(page.getPackageName()) && seen.add(pkg)) found.add(new Entry(r, pm));
                }
                final Collator order = Collator.getInstance();
                Collections.sort(found, new Comparator<Entry>() {
                    public int compare(Entry a, Entry b) {
                        boolean first = RootSide.GAME.equals(a.pkg), second = RootSide.GAME.equals(b.pkg);
                        if (first != second) return first ? -1 : 1;
                        int n = order.compare(a.label, b.label);
                        return n == 0 ? a.pkg.compareTo(b.pkg) : n;
                    }
                });
                page.runOnUiThread(new Runnable() {
                    public void run() {
                        if (!sheet.isShowing() || page.isDestroyed()) return;
                        all.addAll(found);
                        loaded = true;
                        filter();
                    }
                });
            }
        }, "FrameGen-apps").start();
    }

    private void filter() {
        String term = search.getText().toString().trim().toLowerCase(Locale.ROOT);
        shown.clear();
        for (Entry entry : all) if (entry.search.contains(term)) shown.add(entry);
        if (loaded) empty.setText(term.length() == 0 ? "No launchable apps found" : "No matching apps");
        notifyDataSetChanged();
    }

    public int getCount() { return shown.size(); }
    public Object getItem(int pos) { return shown.get(pos); }
    public long getItemId(int pos) { return pos; }

    public View getView(int pos, View old, ViewGroup parent) {
        Row row;
        if (old == null) {
            row = new Row();
            LinearLayout box = page.row();
            box.setPadding(page.dp(4), page.dp(8), page.dp(6), page.dp(8));
            box.setMinimumHeight(page.dp(61));
            row.icon = new ImageView(page);
            box.addView(row.icon, page.dp(36), page.dp(36));
            LinearLayout names = page.column();
            names.setPadding(page.dp(12), 0, page.dp(6), 0);
            row.label = page.type("", 15, MainActivity.INK, true);
            row.pkg = page.type("", 12, MainActivity.MUTED, false);
            row.label.setSingleLine();
            row.label.setEllipsize(TextUtils.TruncateAt.END);
            row.pkg.setSingleLine();
            row.pkg.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            names.addView(row.label);
            names.addView(row.pkg);
            box.addView(names, new LinearLayout.LayoutParams(0, -2, 1));
            row.tick = page.type("✓", 18, MainActivity.MINT, true);
            box.addView(row.tick);
            box.setTag(row);
            old = box;
        } else {
            row = (Row)old.getTag();
        }
        Entry entry = shown.get(pos);
        Drawable icon = icons.get(entry.pkg);
        if (icon == null) {
            icon = entry.info.loadIcon(pm);
            if (icon != null) icons.put(entry.pkg, icon);
        }
        row.icon.setImageDrawable(icon);
        row.label.setText(entry.label);
        row.pkg.setText(entry.pkg);
        row.tick.setVisibility(selected.equals(entry.pkg) ? View.VISIBLE : View.GONE);
        return old;
    }
}
