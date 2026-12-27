import pathlib, re, sys
L = pathlib.Path("android/app/src/main/java/com/shakahuang/dmc5recomp/Launcher.java")
s = L.read_text()
new_method = '''
    /** Folder browser over real paths (needs All Files Access). */
    private void browseFolder(File dir) {
        File[] kids = dir.listFiles(f -> f.isDirectory() && !f.getName().startsWith("."));
        List<File> dirs = new ArrayList<>();
        if (kids != null) java.util.Collections.addAll(dirs, kids);
        dirs.sort((x, y) -> x.getName().compareToIgnoreCase(y.getName()));
        File parent = dir.getParentFile();
        boolean hasParent = parent != null
                && dir.getAbsolutePath().length() > Environment.getExternalStorageDirectory().getAbsolutePath().length();
        List<String> names = new ArrayList<>();
        if (hasParent) names.add("\\u2B06  ..");
        for (File d : dirs) names.add("\\uD83D\\uDCC1  " + d.getName() + (GameImporter.installed(d) ? "   \\u2713 game found" : ""));
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(20), dp(16), dp(20), dp(8));
        box.setBackgroundColor(Color.rgb(24, 10, 12));
        TextView title = new TextView(this);
        title.setText("Choose Game Folder");
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        box.addView(title);
        TextView path = new TextView(this);
        path.setText(dir.getAbsolutePath());
        path.setTextColor(Color.rgb(236, 132, 134));
        path.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        path.setPadding(0, dp(4), 0, dp(12));
        box.addView(path);
        android.widget.ListView list = new android.widget.ListView(this);
        list.setDividerHeight(0);
        list.setAdapter(new android.widget.ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, names) {
            @Override public android.view.View getView(int pos, android.view.View v, android.view.ViewGroup p) {
                TextView t = (TextView) super.getView(pos, v, p);
                t.setTextColor(Color.WHITE);
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
                t.setPadding(dp(12), dp(14), dp(12), dp(14));
                return t;
            }
        });
        box.addView(list, new LinearLayout.LayoutParams(-1, dp(320)));
        android.app.AlertDialog dlg = new android.app.AlertDialog.Builder(this)
                .setView(box)
                .setPositiveButton("Use this folder", (d, w) -> {
                    if (GameImporter.installed(dir)) {
                        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                                .putString(PREF_GAME_DIR, dir.getAbsolutePath()).apply();
                        refresh();
                    } else {
                        status.setText("DevilMayCry5.exe / re_chunk_000.pak not found in " + dir.getAbsolutePath());
                    }
                })
                .setNegativeButton(android.R.string.cancel, null)
                .create();
        list.setOnItemClickListener((p, v, pos, id) -> {
            dlg.dismiss();
            if (hasParent && pos == 0) browseFolder(parent);
            else browseFolder(dirs.get(pos - (hasParent ? 1 : 0)));
        });
        dlg.show();
        dlg.getButton(android.app.AlertDialog.BUTTON_POSITIVE).setTextColor(Color.rgb(236, 132, 134));
        dlg.getButton(android.app.AlertDialog.BUTTON_NEGATIVE).setTextColor(Color.GRAY);
    }

'''
pat = re.compile(r"\n    private void browseFolder\(File dir\) \{.*?\n    private void pickPack\(\) \{", re.S)
if not pat.search(s):
    print("ANCHOR HILANG"); sys.exit(1)
s = pat.sub(lambda m: "\n" + new_method + "    private void pickPack() {", s, count=1)
L.write_text(s)
print("PATCH OK")
