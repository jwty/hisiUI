// hisi/libmsettings -- KG-NVR2018L
//
// MinUI expects a per-platform settings library. HDMI is the only output on
// this box, so detection is a constant.

#include <stddef.h>

#include "msettings.h"

void InitSettings(void) { }
void QuitSettings(void) { }

int GetHDMI(void) { return 1; }     // this box only has HDMI
void SetHDMI(int value) { (void)value; }
