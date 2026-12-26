/* Headless runs only: SDL's dummy video driver has no cursor. */
#include <SDL.h>

static int fake;

static SDL_Cursor *shim_GetCursor(void) { return (SDL_Cursor *)&fake; }
static SDL_Cursor *shim_CreateCursor(const Uint8 *d, const Uint8 *m, int w, int h, int hx, int hy)
{
	return (SDL_Cursor *)&fake;
}
static void shim_SetCursor(SDL_Cursor *c) {}
static void shim_FreeCursor(SDL_Cursor *c) {}

#define INTERPOSE(repl, orig) \
	__attribute__((used)) static const struct { const void *r, *o; } \
	interpose_##orig __attribute__((section("__DATA,__interpose"))) = \
	{ (const void *)repl, (const void *)orig }

INTERPOSE(shim_GetCursor, SDL_GetCursor);
INTERPOSE(shim_CreateCursor, SDL_CreateCursor);
INTERPOSE(shim_SetCursor, SDL_SetCursor);
INTERPOSE(shim_FreeCursor, SDL_FreeCursor);
