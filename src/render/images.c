#include "images.h"
#include "links.h"
#include <SDL3_image/SDL_image.h>
#include "platform.h"
#include "timing.h"

/* Remote images larger than this are not downloaded. */
#define REMOTE_MAX_BYTES (32u * 1024u * 1024u)

static Image **cache;
static int cache_count, cache_cap;
static SDL_Mutex *lock;
static Uint32 wake;
static SDL_AtomicInt done_count;

typedef struct Job { Image *img; char *path; bool remote; } Job;

static bool is_remote(const char *url, size_t n)
{
    return (n > 7 && SDL_strncasecmp(url, "http://", 7) == 0) ||
           (n > 8 && SDL_strncasecmp(url, "https://", 8) == 0);
}


static int SDLCALL load_main(void *arg)
{
    Job *job = arg;
    TIMING_THREAD("image");
    SDL_Surface *s = NULL;
    if (job->remote) {
        size_t len = 0;
        void *data = platform_http_get(job->path, REMOTE_MAX_BYTES, &len);
        TIMING_EVENT("download image %s (%u bytes)", job->path, (unsigned)len);
        if (data) {
            SDL_IOStream *io = SDL_IOFromConstMem(data, len);
            if (io) s = IMG_Load_IO(io, true);
            SDL_free(data);
        }
    } else {
        s = IMG_Load(job->path);
    }
    if (s && s->format != SDL_PIXELFORMAT_RGBA32) {
        SDL_Surface *c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(s);
        s = c;
    }
    TIMING_EVENT("decode image %s", job->path);
    SDL_LockMutex(lock);
    job->img->surface = s;
    if (!s) job->img->state = IMAGE_FAILED;
    SDL_UnlockMutex(lock);
    SDL_AddAtomicInt(&done_count, 1);
    SDL_free(job->path);
    SDL_free(job);
    if (wake) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = wake;
        SDL_PushEvent(&ev);
    }
    return 0;
}

void images_init(Uint32 wake_event)
{
    wake = wake_event;
    lock = SDL_CreateMutex();
}

static char *resolve(const char *doc_path, const char *url, size_t n)
{
    char *u = SDL_strndup(url, n);
    if (is_remote(url, n)) {
        /* Keep the URL as written (query included); drop the #fragment. */
        for (char *q = u; *q; ++q) if (*q == '#') { *q = 0; break; }
        return u;
    }
    /* Strip a "file://" prefix and any #fragment / ?query. */
    char *p = u;
    if (SDL_strncasecmp(p, "file:///", 8) == 0) p += 8;
    else if (SDL_strncasecmp(p, "file://", 7) == 0) p += 7;
    for (char *q = p; *q; ++q) if (*q == '#' || *q == '?') { *q = 0; break; }
    /* Percent-decode. */
    char *w = p;
    for (char *q = p; *q; ++q) {
        if (q[0] == '%' && SDL_isxdigit(q[1]) && SDL_isxdigit(q[2])) {
            char hex[3] = {q[1], q[2], 0};
            *w++ = (char)SDL_strtol(hex, NULL, 16);
            q += 2;
        } else {
            *w++ = *q;
        }
    }
    *w = 0;

    char *out = link_resolve(doc_path, p); /* "/img/x.png": from the repository root */
    SDL_free(u);
    return out;
}

Image *images_get(const char *doc_path, const char *url, size_t url_len)
{
    char *key = resolve(doc_path, url, url_len);
    for (int i = 0; i < cache_count; ++i) {
        if (SDL_strcmp(cache[i]->key, key) == 0) {
            SDL_free(key);
            return cache[i];
        }
    }
    Image *img = SDL_calloc(1, sizeof(Image));
    img->key = key;
    img->marked = true; /* asked for by the document on screen */
    if (cache_count == cache_cap) {
        cache_cap = cache_cap ? cache_cap * 2 : 16;
        cache = SDL_realloc(cache, sizeof(Image *) * (size_t)cache_cap);
    }
    cache[cache_count++] = img;

    /* http(s) images are downloaded on the worker thread; other schemes
     * (ftp:, data:, ...) are not supported and show their alt text. */
    bool remote = is_remote(url, url_len);
    bool other_scheme = !remote && SDL_strstr(key, "://") && SDL_strncasecmp(url, "file:", 5) != 0;
    /* An image on another computer's share ("//server/share/x.png") would be
     * fetched over SMB as soon as the document is shown, sending the
     * user's Windows sign-in (NTLM) to whoever wrote the document. */
    bool foreign_share = !remote && link_is_foreign_unc(doc_path, key);
    if (other_scheme || foreign_share || url_len == 0) {
        img->state = IMAGE_FAILED;
        return img;
    }
    img->state = IMAGE_LOADING;
    Job *job = SDL_malloc(sizeof(Job));
    job->img = img;
    job->path = SDL_strdup(key);
    job->remote = remote;
    SDL_Thread *t = SDL_CreateThread(load_main, "mdv-image", job);
    if (t) SDL_DetachThread(t);
    else load_main(job);
    return img;
}

bool images_pump(SDL_Renderer *r)
{
    if (SDL_GetAtomicInt(&done_count) == 0) return false;
    SDL_SetAtomicInt(&done_count, 0);
    bool changed = false;
    SDL_LockMutex(lock);
    for (int i = 0; i < cache_count; ++i) {
        Image *img = cache[i];
        if (img->state == IMAGE_LOADING && img->surface) {
            img->texture = SDL_CreateTextureFromSurface(r, img->surface);
            img->w = img->surface->w;
            img->h = img->surface->h;
            SDL_DestroySurface(img->surface);
            img->surface = NULL;
            img->state = img->texture ? IMAGE_READY : IMAGE_FAILED;
            if (img->texture) SDL_SetTextureScaleMode(img->texture, SDL_SCALEMODE_LINEAR);
            changed = true;
        } else if (img->state == IMAGE_FAILED && img->w == 0) {
            img->w = -1; /* report each failure once */
            changed = true;
        }
    }
    SDL_UnlockMutex(lock);
    return changed;
}

bool images_loading(void)
{
    bool loading = false;
    SDL_LockMutex(lock);
    for (int i = 0; i < cache_count && !loading; ++i) loading = cache[i]->state == IMAGE_LOADING;
    SDL_UnlockMutex(lock);
    return loading;
}

void images_mark_begin(void)
{
    for (int i = 0; i < cache_count; ++i) cache[i]->marked = false;
}

void images_mark(const char *doc_path, const char *url, size_t url_len)
{
    if (cache_count == 0) return;
    char *key = resolve(doc_path, url, url_len);
    if (!key) return;
    for (int i = 0; i < cache_count; ++i) {
        if (SDL_strcmp(cache[i]->key, key) == 0) {
            cache[i]->marked = true;
            break;
        }
    }
    SDL_free(key);
}

bool images_sweep_due(void)
{
    bool due = false;
    SDL_LockMutex(lock);
    for (int i = 0; i < cache_count && !due; ++i)
        due = !cache[i]->marked && cache[i]->state != IMAGE_LOADING;
    SDL_UnlockMutex(lock);
    return due;
}

void images_sweep(void)
{
    int kept = 0;
    SDL_LockMutex(lock);
    for (int i = 0; i < cache_count; ++i) {
        Image *img = cache[i];
        /* A worker still writes into an image that is loading. */
        if (img->marked || img->state == IMAGE_LOADING) {
            cache[kept++] = img;
            continue;
        }
        if (img->texture) SDL_DestroyTexture(img->texture);
        if (img->surface) SDL_DestroySurface(img->surface);
        SDL_free(img->key);
        SDL_free(img);
    }
    cache_count = kept;
    SDL_UnlockMutex(lock);
}

void images_shutdown(void)
{
    /* Worker threads may still run; leave entries they reference alone. */
    for (int i = 0; i < cache_count; ++i) {
        if (cache[i]->texture) SDL_DestroyTexture(cache[i]->texture);
        cache[i]->texture = NULL;
    }
}
