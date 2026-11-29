/* VanaCore's sky (sky.c, [graphics] sky): drawn in place of the game's dome. True Sky's first phase (research/true-sky.md): the
 * dome's own colours drawn again by VanaCore, so the atmosphere, clouds and rain can be built on it. Direct3D 12 (gfx_sky). */
#pragma once

#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* [graphics] sky: enabled; log 1: a line in the log as the sky takes the dome, or lets it be (sky.log); the pictures (sky.images,
 * sky_picture) and their look: match 0 their own colours to 1 graded to the dome's, brightness, horizon (radians up), sun 1 each
 * turned so its brightest spot lies at the game's sun's bearing (or the moon's) */
typedef struct SkySettings
{
    int enabled;
    int log;
    int images;
    float match, brightness, horizon;
    int sun;
    int clouds; /* 1: the game's cloud layers kept over the pictures (sky.clouds); 0 left out while they show (sky_hides) */
} SkySettings;

void sky_configure(const SkySettings* settings);
/* A picture into slot 0 or 1 (copied; NULL lets the slot go): an equirectangular panorama's upper half, w x h 0xAARRGGBB rows from
 * the zenith down to the horizon; sun_u where across it its sun is (0 to 1; below 0 none); mean its colour in GFX_SKY_MEANS bands
 * from the horizon up. It goes to the GPU at the next sky drawn */
void sky_picture(unsigned slot, const uint32_t* argb, uint32_t w, uint32_t h, float sun_u, const float mean[GFX_SKY_MEANS][3]);
/* Each frame: the slots shown (a, b; -1 none), mixed by mix (0 a to 1 b), over the dome's colours by strength (0 none to 1) */
void sky_show(int a, int b, float mix, float strength);
/* A weather's sky borrowed from another zone's files (d3d8_weather_look.h): the dome's colours laid over the game's by `k` (0 none
 * to 1 all), from 8 slices' colours (0 to 1) at their heights (0 the horizon, 1 the zenith). While k is over 0 the dome is taken
 * and drawn by VanaCore as [graphics] sky does, whatever that's set to (Direct3D 12; Direct3D 11 keeps the game's dome) */
void sky_set_look(const float slice[8][3], const float elev[8], float k);

/* A 3D draw into the frame's world (d3d8.c draw_packet), before it's drawn: number its place among the world's draws this frame (1
 * the first), round_camera 1 when its view and world matrices move nothing (the camera at their origin). The game's dome is the
 * world's first draws, triangle strips of colour round the camera from the horizon up (phase 0's captures): each one's vertices are
 * taken into the sky's rings and the draw is skipped (1). The first draw after them that isn't one gets 2: draw the sky (sky_flush)
 * just before it, into its target. 0: nothing to do. */
int sky_scene_draw(const GfxDraw* d, uint32_t prim, uint32_t nverts, uint32_t number, int round_camera);
/* The sky drawn into the target bound now (the world's), from the dome's rings taken this frame */
void sky_flush(void);
/* A 3D draw (d3d8.c), its view and world matrices: 1 when it's one of the game's cloud layers and the sky's pictures were drawn
 * this frame: left out, as the clouds (dishes wider than a zone round the camera, drawn after the world, blended and mostly
 * opaque) cover the whole sky over them. 0 draw it */
int sky_hides(const GfxDraw* d, uint32_t nverts, const float* view, const float* world);

#ifdef __cplusplus
}
#endif
