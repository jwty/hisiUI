# DOOM.pak

Doom launcher, running the Woof engine; refer to Woof docs for compatibility.

Selecting a WAD runs it directly. Selecting a `.doom` file runs it through its
descriptor: one `KEY=value` per line, `#` comments and blank lines ignored.

```
IWAD=freedoom2.wad   # required: IWAD or PWAD (in Roms/Doom (DOOM)/, or absolute)
NAME=My mod set      # optional: save directory name (defaults to the file name)
MOD=mods/foo.wad     # repeatable: WAD/PWAD/PK3 loaded with -file
DEH=deh/foo.deh      # repeatable: DEHACKED patch loaded with -deh
COMPLEVEL=mbf21      # optional: vanilla, boom, mbf, mbf21
DIFF=3               # optional: skill 1-5
MAP=01               # optional: start map (Doom 1 e2m3 is "23")
ENGINE=woof          # optional: engine name (only woof ships)
-- end --
```

Leave `DIFF`/`MAP` out to boot to the title screen. Each entry gets its own
directory under `Saves/Doom (DOOM)/` where its config and save files are kept.

## Mods

MinUI lists every file in `Roms/Doom (DOOM)/`. Keep PWAD/PK3 files in a
subfolder (e.g. `mods/`) and reference them from the descriptor; a bare PWAD
selected directly runs on its own without the descriptor's settings or
complevel.
