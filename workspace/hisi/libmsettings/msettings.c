// hisi/libmsettings -- KG-NVR2018L
//
// MinUI expects a per-platform settings library: brightness, volume, headphone
// jack, HDMI detection and mute.  This board has none of that as a system
// service, so most of it is a constant.  Volume is the one that matters (the
// launcher's OSD and minarch's mixer); wire it to ALSA when audio is needed.

#include <stddef.h>

#include "msettings.h"

static int volume = 10;   // 0-20
static int mute = 0;

void InitSettings(void) { }
void QuitSettings(void) { }

int GetBrightness(void) { return 10; }
void SetRawBrightness(int value) { (void)value; }
void SetBrightness(int value) { (void)value; }

int GetVolume(void) { return volume; }
void SetRawVolume(int value) { (void)value; }
void SetVolume(int value) { volume = value; }

int GetJack(void) { return 0; }
void SetJack(int value) { (void)value; }

int GetHDMI(void) { return 1; }     // this box only has HDMI
void SetHDMI(int value) { (void)value; }

int GetMute(void) { return mute; }
void SetMute(int value) { mute = value; }
