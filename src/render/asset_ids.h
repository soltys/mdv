/* Resource ids shared by assets.rc (RCDATA) and the C code.
 * Kept free of C syntax so rc.exe can include it. */
#ifndef MDV_ASSET_IDS_H
#define MDV_ASSET_IDS_H

#define ASSET_SANS_REGULAR       101
#define ASSET_SANS_ITALIC        102
#define ASSET_SANS_MEDIUM        103
#define ASSET_SANS_BOLD          104
#define ASSET_SANS_BOLD_ITALIC   105
#define ASSET_SANS_LIGHT         106
#define ASSET_ROBOTO_MONO        107
#define ASSET_ROBOTO_MONO_ITALIC 108
#define ASSET_NOTO_EMOJI         109
#define ASSET_NVIM_INIT          110
#define ASSET_ROBOTO_MONO_BOLD   111
#define ASSET_ROBOTO_MONO_BOLD_ITALIC 112
#define ASSET_NOTO_MATH          113
#define ASSET_NOTO_SYMBOLS2      114
/* Source Serif 4: the serif body font (default; F7 / --serif / --sans). */
#define ASSET_SERIF_REGULAR      115
#define ASSET_SERIF_ITALIC       116
#define ASSET_SERIF_MEDIUM       117
#define ASSET_SERIF_BOLD         118
#define ASSET_SERIF_BOLD_ITALIC  119
/* Linux: the window icon as a PNG (art/png/mdv-icon@8x.png). Windows takes
 * MDV_APP_ICON below instead. */
#define ASSET_APP_ICON_PNG       120

/* Application icon (art/png/mdv-icon.ico, drawn in art/sprites.txt). It is the
 * first icon in the exe, so Explorer shows it and SDL uses it for the window
 * class (taskbar, title bar) without any code. */
#define MDV_APP_ICON              1

#endif
