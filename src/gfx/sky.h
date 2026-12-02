/* VanaCore's sky (sky.c, [graphics] sky): drawn in place of the game's dome. True Sky's first phase (research/true-sky.md): the
 * dome's own colours drawn again by VanaCore, so the atmosphere, clouds and rain can be built on it. Direct3D 12 (gfx_sky). */
#pragma once

#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* [graphics] sky: enabled; log 1: a line in the log as the sky takes the dome, or lets it be (sky.log); clouds 1: VanaCore's
 * clouds (sky.clouds) and their amount (times the weather's cover), speed, size, brightness and height, and how
 * many high streaks (times the weather's); gameclouds 1: the game's own cloud layers kept over them
 * (sky.gameclouds; 0 left out while VanaCore's are drawn: sky_hides) */
typedef struct SkySettings
{
    int enabled;
    int log;
    int clouds;
    float amount, speed, size, brightness, height, streaks;
    int gameclouds;
    int below; /* clouds under the camera too: 0 never, 1 in the Sky zones (sky_zone), 2 in every zone */
    int hide_upper; /* in the Sky zones, the clouds overhead left out (their wisps too): the ones below stay */
    float below_sun; /* how much of the sun's light the clouds below take with the sun overhead (0 to 1) */
    int below_streaks; /* the high wisps over the clouds below too */
} SkySettings;

void sky_configure(const SkySettings* settings);
/* Each frame: the weather shown (0x057's id: the server's, or a Weather preview's; -1 not known, taken as clear), which sets how
 * much of the sky the clouds cover and how dark they are */
void sky_weather(int weather);
/* The zone the player is in (d3d8_set_grass_zone), for the clouds under the camera in the Sky zones (sky.clouds.below) */
void sky_zone(int zone);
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
/* An addon's or a plugin's 3D draw into the world's target as a scene begins or ends (d3d8.c d3d8_addon_scene): not one of the
 * world's, so not counted among them, but there before the dome's. The next sky drawn goes behind it */
void sky_addon_draw(void);
/* A 3D draw (d3d8.c), its view and world matrices: 1 when it's one of the game's cloud layers and VanaCore's clouds were drawn
 * this frame: left out, as the game's (dishes wider than a zone round the camera, drawn after the world, blended and mostly
 * opaque) cover the whole sky over them. 0 draw it */
int sky_hides(const GfxDraw* d, uint32_t nverts, const float* view, const float* world);

/* 1 for the game's sun or moon (d, with its view and world matrices) while VanaCore's clouds are drawn: they dim it
 * (GfxDraw.sky_obj) */
int sky_object(const GfxDraw* d, const float* view, const float* world);

#ifdef __cplusplus
}
#endif
