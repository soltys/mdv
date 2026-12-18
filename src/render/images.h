#ifndef MDV_IMAGES_H
#define MDV_IMAGES_H

#include <stdbool.h>
#include <SDL3/SDL.h>

/* Images referenced by the document, decoded on worker threads. */
typedef enum { IMAGE_LOADING, IMAGE_READY, IMAGE_FAILED } ImageState;

typedef struct Image {
    char *key;              /* resolved path, or the URL for http(s) */
    ImageState state;
    SDL_Texture *texture;
    int w, h;
    SDL_Surface *surface;   /* handed over by the worker */
    bool marked;            /* images_mark: still used by an open document */
} Image;

void images_init(Uint32 wake_event);
/* Returns the cache entry for `url` relative to the document at doc_path,
 * starting a background load the first time. http(s) URLs are downloaded
 * on the worker thread (WinHTTP); other remote schemes fail. */
Image *images_get(const char *doc_path, const char *url, size_t url_len);
/* Uploads finished decodes to textures; true if any image changed. */
bool images_pump(SDL_Renderer *r);
/* True while any image is still being decoded (or not yet uploaded). */
bool images_loading(void);
void images_shutdown(void);

/* Frees the images no open document uses any more: images_mark_begin, then
 * images_mark for every image of every open document (the same arguments
 * as images_get), then images_sweep. Only call images_sweep when nothing
 * outside those documents holds an Image pointer (the view's layout of
 * a document it no longer shows, for example). Images still loading are
 * kept until a later sweep. */
void images_mark_begin(void);
void images_mark(const char *doc_path, const char *url, size_t url_len);
void images_sweep(void);
/* True when an image the last sweep had to keep (it was still loading)
 * has finished: sweep again. */
bool images_sweep_due(void);

#endif
