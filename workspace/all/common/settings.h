#ifndef SETTINGS_H
#define SETTINGS_H

// Frontend-wide settings shared by the launcher and minarch: the idle
// intervals in seconds (0 disables a step) and the in-game sleep flag.
// Per-core overrides, if any, stay in minarch's own config.

enum {
	SETTING_DIM_AFTER,
	SETTING_SLEEP_AFTER,
	SETTING_IN_GAME_SLEEP,
	SETTING_COUNT,
};

#define SETTING_DIM_NAME      "Dim After"
#define SETTING_SLEEP_NAME    "Sleep Timer"
#define SETTING_IN_GAME_NAME  "In-Game Sleep & Quit"
#define SETTING_DIM_DESC      "Dim the screen after a period of inactivity."
#define SETTING_SLEEP_DESC    "Press any key to wake up."
#define SETTING_IN_GAME_DESC  "When the menu is open, Sleep Timer saves core state and exits, restarting itself on wake up.\nThis option applies the same behaviour when the menu is closed."

#define SETTING_DIM_AFTER_DEFAULT    120
#define SETTING_SLEEP_AFTER_DEFAULT  600
#define SETTING_IN_GAME_SLEEP_DEFAULT 0

#define SETTINGS_DIM_VALUES     4
#define SETTINGS_SLEEP_VALUES   4
#define SETTINGS_INGAME_VALUES  2

// The *_override lists carry "Launcher" in front of the same labels.
extern char* Settings_dim_labels[];
extern char* Settings_dim_override_labels[];
extern int   Settings_dim_seconds[];
extern int   Settings_dim_seconds_count;

extern char* Settings_sleep_labels[];
extern char* Settings_sleep_override_labels[];
extern int   Settings_sleep_seconds[];
extern int   Settings_sleep_seconds_count;

extern char* Settings_ingame_labels[];
extern char* Settings_ingame_override_labels[];

void Settings_init(void);          // load settings.cfg, migrating idle.cfg once
int  Settings_get(int which);      // seconds, or 0/1 for the sleep flag
void Settings_set(int which, int value);
void Settings_write(void);

#endif
