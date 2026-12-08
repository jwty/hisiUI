#include <stdio.h>
#include <string.h>

#include "defines.h"
#include "utils.h"
#include "settings.h"

char* Settings_dim_labels[] = { "Off", "1 min", "2 min", "5 min", NULL };
char* Settings_dim_override_labels[] = { "Launcher", "Off", "1 min", "2 min", "5 min", NULL };
int Settings_dim_seconds[] = { 0, 60, 120, 300 };
int Settings_dim_seconds_count = 4;

char* Settings_sleep_labels[] = { "Off", "10 min", "30 min", "60 min", NULL };
char* Settings_sleep_override_labels[] = { "Launcher", "Off", "10 min", "30 min", "60 min", NULL };
int Settings_sleep_seconds[] = { 0, 600, 1800, 3600 };
int Settings_sleep_seconds_count = 4;

char* Settings_ingame_labels[] = { "Off", "On", NULL };
char* Settings_ingame_override_labels[] = { "Launcher", "Off", "On", NULL };

static const char* keys[SETTING_COUNT] = {
	"dim_after",
	"sleep_after",
	"in_game_sleep",
};
static const int defaults[SETTING_COUNT] = {
	SETTING_DIM_AFTER_DEFAULT,
	SETTING_SLEEP_AFTER_DEFAULT,
	SETTING_IN_GAME_SLEEP_DEFAULT,
};
static int values[SETTING_COUNT];

void Settings_init(void) {
	// idle.cfg is the pre-settings location. Read it once, then write the
	// new file so every reader agrees from here on.
	int migrate = !exists(SETTINGS_PATH) && exists(IDLE_PATH);
	const char* path = migrate ? IDLE_PATH : SETTINGS_PATH;
	int changed = 0;
	for (int i=0; i<SETTING_COUNT; i++) {
		int read = getCfgInt(path, keys[i], defaults[i]);
		values[i] = read;
		if (i==SETTING_DIM_AFTER) {
			int ok = 0;
			for (int j=0; j<Settings_dim_seconds_count; j++) {
				if (Settings_dim_seconds[j]==read) { ok = 1; break; }
			}
			if (!ok) values[i] = SETTING_DIM_AFTER_DEFAULT;
		}
		else if (i==SETTING_SLEEP_AFTER) {
			int ok = 0;
			for (int j=0; j<Settings_sleep_seconds_count; j++) {
				if (Settings_sleep_seconds[j]==read) { ok = 1; break; }
			}
			if (!ok) values[i] = SETTING_SLEEP_AFTER_DEFAULT;
		}
		else if (read!=0 && read!=1) {
			values[i] = SETTING_IN_GAME_SLEEP_DEFAULT;
		}
		if (values[i]!=read) changed = 1;
	}
	if (migrate || changed) Settings_write();
}

int Settings_get(int which) {
	if (which < 0 || which >= SETTING_COUNT) return 0;
	return values[which];
}

void Settings_set(int which, int value) {
	if (which < 0 || which >= SETTING_COUNT) return;
	values[which] = value;
}

void Settings_write(void) {
	char contents[128];
	snprintf(contents, sizeof(contents),
	         "dim_after=%d\nsleep_after=%d\nin_game_sleep=%d\n",
	         values[SETTING_DIM_AFTER], values[SETTING_SLEEP_AFTER],
	         values[SETTING_IN_GAME_SLEEP]);
	putFile(SETTINGS_PATH, contents);
}
