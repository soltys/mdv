#ifndef MDV_FONTS_H
#define MDV_FONTS_H

#include <stdbool.h>
#include <SDL3_ttf/SDL_ttf.h>

typedef enum FontFace {
    FONT_REGULAR,
    FONT_ITALIC,
    FONT_MEDIUM,
    FONT_BOLD,
    FONT_BOLD_ITALIC,
    FONT_LIGHT,
    FONT_MONO,
    FONT_MONO_ITALIC,
    FONT_MONO_BOLD,
    FONT_MONO_BOLD_ITALIC,
    /* Source Serif 4: the serif body font (fonts_body_face). MEDIUM is its
     * Semibold, as FONT_MEDIUM is Open Sans SemiBold. */
    FONT_SERIF,
    FONT_SERIF_ITALIC,
    FONT_SERIF_MEDIUM,
    FONT_SERIF_BOLD,
    FONT_SERIF_BOLD_ITALIC,
    FONT_FACE_COUNT
} FontFace;

/* Initialises SDL_ttf and opens the faces needed for the first frame
 * (Source Serif 4 instead of Open Sans for the body text when serif is set).
 * Safe to call from a worker thread before SDL_Init(); the main thread must
 * not touch any other fonts_* function until this has returned. */
bool fonts_init(float warm_px, bool serif);

/* The serif counterpart of a proportional Open Sans face (Regular, Italic,
 * Medium, Bold, Bold Italic) when serif is set; any other face as it is. */
FontFace fonts_body_face(FontFace face, bool serif);

/* Any thread: starts unpacking the Source Serif 4 faces in the background
 * (called when the reader switches to serif). */
void fonts_prefetch_serif(void);

/* Main thread only. Returns a font for the face at the given pixel size,
 * with the symbol fonts attached as fallbacks (and Noto Color Emoji once
 * fonts_get_emoji() has opened it for that size). Fonts from fonts_get()
 * are kept until shutdown: the UI (title bar, tabs, outline, editor) holds
 * on to them. */
TTF_Font *fonts_get(FontFace face, float px);

/* Noto Color Emoji at the given size (main thread only). Opened on the
 * first call for a size, so only ask when there really is an emoji. */
TTF_Font *fonts_get_emoji(float px);

/* The same for the document preview, whose sizes change with zoom. These
 * fonts are freed by fonts_doc_collect() once no font of their size was
 * asked for since fonts_doc_begin(). Anything that keeps one of these
 * pointers must ask for it again (or fonts_touch() it) after every
 * fonts_doc_begin(); a TTF_Text made with a freed font loses its font. */
TTF_Font *fonts_doc(FontFace face, float px);
TTF_Font *fonts_doc_emoji(float px);
/* Marks a document font as still used (no effect on other pointers). */
void fonts_touch(TTF_Font *font);
/* Marks the face at that size as used only if it is already open. */
void fonts_doc_keep(FontFace face, float px);
/* The preview starts a layout from scratch: every document font counts as
 * unused until it is asked for again. */
void fonts_doc_begin(void);
/* The layout is complete: frees the document fonts of every size that
 * was not used since fonts_doc_begin(), with their fallbacks, glyphs and
 * subpixel faces. Returns how many fonts were closed (0: nothing changed). */
int fonts_doc_collect(void);

/* Any thread: starts unpacking the emoji font in the background (the
 * loader calls this for documents that contain emoji). */
void fonts_prefetch_emoji(void);

void fonts_shutdown(void);

#endif
