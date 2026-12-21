#ifndef MDV_SETTINGS_H
#define MDV_SETTINGS_H

#include <stdbool.h>

/* What mdv remembers between runs, in %LOCALAPPDATA%\soltys\mdv\settings.ini
 * (where the installer puts mdv.exe by default; other systems: SDL's pref
 * path). A small key=value text file, read once at
 * startup before anything else and written when mdv closes (only when
 * something changed). Unknown keys and bad values are ignored. */
typedef struct Settings {
    int theme;          /* CLI_THEME_*: follow the system, or light / dark */
    bool serif;         /* Source Serif 4 body text (false: Open Sans) */
    float zoom;         /* preview zoom, 0.5 to 3 */
    int text_size;      /* preview base text size in px at 100% (10 to 32, 16) */
    bool vertical;      /* split side by side (false: stacked) */
    bool editor_second; /* editor on the right / bottom */
    bool has_window;    /* x, y, w, h hold the last normal window place */
    int x, y, w, h;     /* window position and size when not maximized */
    bool maximized;
    bool software;      /* renderer=software: draw with SDL's software renderer
                         * (only set by hand; mdv itself never changes it) */
} Settings;

/* Fills `s` with the defaults, then whatever the file says. */
void settings_load(Settings *s);

/* Writes `s`, unless the file already says exactly that. */
void settings_save(const Settings *s);

#endif
