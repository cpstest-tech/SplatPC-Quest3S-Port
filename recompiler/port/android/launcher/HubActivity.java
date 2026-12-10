package org.rebrewu.splatoon;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Bundle;
import android.util.Log;
import android.util.TypedValue;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class HubActivity extends Activity {
    private static final String TAG = "SplatPCLauncher";
    private static final int[] LANGUAGE_IDS = {1, 2, 3, 4, 5, 8, 9, 10};
    private static final String[] LANGUAGE_NAMES = {
        "English", "Français", "Deutsch", "Italiano", "Español", "Nederlands", "Português", "Русский"
    };
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private TextView status;
    private TextView version;
    private Button play;
    private boolean checkedThisLaunch;

    @Override
    protected void attachBaseContext(Context base) {
        String locale = base.getSharedPreferences("launcher", MODE_PRIVATE).getString("locale", "");
        if (!locale.isEmpty()) {
            Configuration config = new Configuration(base.getResources().getConfiguration());
            config.setLocale(Locale.forLanguageTag(locale));
            base = base.createConfigurationContext(config);
        }
        super.attachBaseContext(base);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(getColor(R.color.ink_background));
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(24), dp(20), dp(24), dp(20));
        scroll.addView(panel);

        TextView title = label(R.string.app_name, 34);
        title.setTypeface(getResources().getFont(R.font.lilita_one));
        title.setAccessibilityHeading(true);
        panel.addView(title);

        ImageView art = new ImageView(this);
        art.setImageResource(R.drawable.quest_ink);
        art.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        panel.addView(art, new LinearLayout.LayoutParams(-1, dp(115)));

        play = new Button(this);
        play.setText(R.string.play);
        play.setTextColor(Color.BLACK);
        play.setTextSize(21);
        play.setTypeface(getResources().getFont(R.font.lilita_one));
        play.setBackgroundResource(R.drawable.play_button);
        play.setEnabled(false);
        play.setOnClickListener(v -> startActivity(new Intent(Intent.ACTION_MAIN)
                .setClass(this, SplatoonActivity.class).addCategory("com.oculus.intent.category.VR")));
        panel.addView(play, new LinearLayout.LayoutParams(-1, dp(56)));

        status = label(R.string.preparing, 16);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setPadding(0, dp(12), 0, dp(12));
        panel.addView(status);

        try {
            File settings = LauncherSettings.external(this, "settings.ini");
            File vr = LauncherSettings.external(this, "vr.ini");
            addGameOptions(panel, settings, vr);
        } catch (IOException e) {
            Log.e(TAG, "Reading Quest settings", e);
        }
        panel.addView(label(R.string.interface_language, 16));
        Spinner locales = spinner(new String[] {"English", "Italiano"});
        int languageIndex = getResources().getConfiguration().getLocales().get(0).getLanguage().equals("it") ? 1 : 0;
        locales.setSelection(languageIndex);
        locales.setOnItemSelectedListener(new Selection(index -> {
            if (index != languageIndex) {
                getSharedPreferences("launcher", MODE_PRIVATE).edit()
                        .putString("locale", index == 1 ? "it" : "en").apply();
                recreate();
            }
        }));
        panel.addView(locales);

        version = label(R.string.version, 14);
        version.setText("");
        panel.addView(version);
        setContentView(scroll);
    }

    @Override
    protected void onResume() {
        super.onResume();
        worker.execute(this::refresh);
    }

    @Override
    protected void onDestroy() {
        worker.shutdownNow();
        super.onDestroy();
    }

    private void refresh() {
        InstalledGame game;
        try {
            if (LauncherSettings.external(this, ".install/installing").exists()) {
                publish(false, R.string.install_interrupted, "");
                return;
            }
            LegacyData.migrate(this);
            game = InstalledGame.importFromPC(this);
        } catch (Exception e) {
            Log.e(TAG, "Importing game from Builder", e);
            game = InstalledGame.current(this);
            if (game == null) {
                publish(false, R.string.import_failed, "");
                return;
            }
        }
        try {
            RuntimeUpdates updates = new RuntimeUpdates(this);
            publish(game != null, message(game, updates), updates.version());
            if (!checkedThisLaunch && game != null) {
                checkedThisLaunch = true;
                File settings = LauncherSettings.external(this, "settings.ini");
                if (!"0".equals(LauncherSettings.get(settings, "quest_update_check", "1"))) {
                    updates.check(game, LauncherSettings.get(settings, "quest_update_url", ""));
                    publish(true, message(game, updates), updates.version());
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Checking for runtime updates", e);
        }
    }

    private int message(InstalledGame game, RuntimeUpdates updates) {
        if (game == null) return R.string.install_required;
        switch (updates.statusCode()) {
            case RuntimeUpdates.PC_REQUIRED: return R.string.update_pc;
            case RuntimeUpdates.UPDATE_READY: return R.string.update_ready;
            case RuntimeUpdates.ROLLED_BACK: return R.string.rollback;
            default: return R.string.ready;
        }
    }

    private void publish(boolean ready, int message, String versionName) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            play.setEnabled(ready);
            status.setText(message);
            version.setText(getString(R.string.version, versionName));
        });
    }

    private void addGameOptions(LinearLayout panel, File settings, File vr) throws IOException {
        panel.addView(label(R.string.game_language, 16));
        Spinner languages = spinner(LANGUAGE_NAMES);
        String defaultLanguage = getResources().getConfiguration().getLocales().get(0).getLanguage().equals("it") ? "4" : "1";
        String selected = LauncherSettings.get(settings, "console_language", defaultLanguage);
        for (int i = 0; i < LANGUAGE_IDS.length; i++) {
            if (selected.equals(Integer.toString(LANGUAGE_IDS[i]))) languages.setSelection(i);
        }
        languages.setOnItemSelectedListener(new Selection(index -> {
            String language = Integer.toString(LANGUAGE_IDS[index]);
            if (languages.getTag() != null || !language.equals(selected)) save(settings, "console_language", language);
            languages.setTag(Boolean.TRUE);
        }));
        panel.addView(languages);
        addSwitch(panel, R.string.theater, vr, "theater", "0");
        addSwitch(panel, R.string.auto_updates, settings, "quest_update_check", "1");
    }

    private void addSwitch(LinearLayout panel, int text, File path, String key, String fallback) throws IOException {
        Switch toggle = new Switch(this);
        toggle.setText(text);
        toggle.setMinHeight(dp(44));
        toggle.setChecked("1".equals(LauncherSettings.get(path, key, fallback)));
        toggle.setOnCheckedChangeListener((button, checked) -> save(path, key, checked ? "1" : "0"));
        panel.addView(toggle);
    }

    private void save(File path, String key, String value) {
        try {
            LauncherSettings.put(path, key, value);
        } catch (IOException e) {
            Log.e(TAG, "Saving " + key, e);
            Toast.makeText(this, R.string.settings_failed, Toast.LENGTH_SHORT).show();
        }
    }

    private Spinner spinner(String[] options) {
        Spinner spinner = new Spinner(this);
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, options);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinner.setAdapter(adapter);
        spinner.setMinimumHeight(dp(44));
        return spinner;
    }

    private TextView label(int text, int sp) {
        TextView label = new TextView(this);
        label.setText(text);
        label.setTypeface(getResources().getFont(R.font.nunito));
        label.setTextSize(sp);
        label.setPadding(0, dp(4), 0, dp(4));
        return label;
    }

    private int dp(int value) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value,
                getResources().getDisplayMetrics()));
    }

    private static final class Selection implements android.widget.AdapterView.OnItemSelectedListener {
        interface Callback { void select(int position); }
        private final Callback callback;
        Selection(Callback callback) { this.callback = callback; }
        @Override public void onNothingSelected(android.widget.AdapterView<?> parent) {}
        @Override public void onItemSelected(android.widget.AdapterView<?> parent, View view, int position, long id) {
            callback.select(position);
        }
    }
}
