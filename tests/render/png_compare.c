/* mdv_png_compare ACTUAL.png GOLDEN.png
 *
 * Compares a picture mdv --png made with the committed one. Text is drawn
 * with FreeType on every platform, but layout rounding can differ a little
 * between compilers, so a few pixels may differ: the test fails when the
 * sizes differ or more than 0.5% of the pixels differ clearly (by more than
 * 48 in a colour channel). On failure ACTUAL.diff.png shows the differing
 * pixels in red over a faded copy of the golden picture.
 *
 * MDV_UPDATE_GOLDEN=1 copies ACTUAL.png over GOLDEN.png instead. */
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <stdio.h>

static bool update_mode(void)
{
    const char *u = SDL_getenv("MDV_UPDATE_GOLDEN");
    return u && *u && SDL_strcmp(u, "0") != 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: mdv_png_compare ACTUAL.png GOLDEN.png\n");
        return 2;
    }
    SDL_Surface *got = IMG_Load(argv[1]);
    if (!got) {
        fprintf(stderr, "cannot read %s: %s\n", argv[1], SDL_GetError());
        return 1;
    }
    if (update_mode()) {
        const bool ok = IMG_SavePNG(got, argv[2]);
        printf(ok ? "updated %s\n" : "cannot write %s\n", argv[2]);
        SDL_DestroySurface(got);
        return ok ? 0 : 1;
    }
    SDL_Surface *want = IMG_Load(argv[2]);
    if (!want) {
        fprintf(stderr, "no golden picture %s (run with MDV_UPDATE_GOLDEN=1 to create it)\n", argv[2]);
        SDL_DestroySurface(got);
        return 1;
    }
    SDL_Surface *a = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *b = SDL_ConvertSurface(want, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(got);
    SDL_DestroySurface(want);
    int status = 0;
    if (!a || !b) {
        fprintf(stderr, "cannot convert the pictures: %s\n", SDL_GetError());
        status = 1;
    } else if (a->w != b->w || a->h != b->h) {
        fprintf(stderr, "%s is %d x %d, the golden picture %d x %d\n", argv[1], a->w, a->h, b->w, b->h);
        status = 1;
    } else {
        SDL_Surface *diff = SDL_DuplicateSurface(b);
        long long bad = 0;
        for (int y = 0; y < a->h; ++y) {
            const Uint8 *pa = (const Uint8 *)a->pixels + (size_t)y * (size_t)a->pitch;
            const Uint8 *pb = (const Uint8 *)b->pixels + (size_t)y * (size_t)b->pitch;
            Uint8 *pd = diff ? (Uint8 *)diff->pixels + (size_t)y * (size_t)diff->pitch : NULL;
            for (int x = 0; x < a->w; ++x) {
                int worst = 0;
                for (int c = 0; c < 4; ++c) worst = SDL_max(worst, SDL_abs((int)pa[4 * x + c] - (int)pb[4 * x + c]));
                const bool differs = worst > 48;
                bad += differs;
                if (pd) {
                    Uint8 *p = pd + 4 * x;
                    if (differs) { p[0] = 0xFF; p[1] = 0; p[2] = 0; p[3] = 0xFF; }
                    else { p[0] = (Uint8)(p[0] / 4 + 191); p[1] = (Uint8)(p[1] / 4 + 191); p[2] = (Uint8)(p[2] / 4 + 191); }
                }
            }
        }
        const double share = (double)bad / ((double)a->w * (double)a->h);
        printf("%lld of %d pixels differ (%.3f%%)\n", bad, a->w * a->h, share * 100.0);
        if (share > 0.005) {
            char *path = NULL;
            SDL_asprintf(&path, "%s.diff.png", argv[1]);
            if (diff && path && IMG_SavePNG(diff, path)) fprintf(stderr, "differences: %s\n", path);
            fprintf(stderr, "%s differs from %s (MDV_UPDATE_GOLDEN=1 accepts it)\n", argv[1], argv[2]);
            SDL_free(path);
            status = 1;
        }
        SDL_DestroySurface(diff);
    }
    SDL_DestroySurface(a);
    SDL_DestroySurface(b);
    SDL_Quit();
    return status;
}
