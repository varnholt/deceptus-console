#ifndef RENDER_BLEND_H
#define RENDER_BLEND_H

#include "deceptus/engine.h"

/* drawing between ticks. the simulation runs whole 60 Hz ticks, but a 50 Hz display shows its frames
 * between tick boundaries: drawn at the latest tick, the scene moves one tick on some frames and two
 * on others, and the motion stutters although the game keeps its speed.
 *
 * a backend captures the camera and entity positions before every tick. around drawing,
 * renderBlendBegin moves them to where they were the given fraction of a tick after the start of the
 * latest tick, and renderBlendEnd puts the tick's own values back, bit for bit. the simulation never
 * sees a drawn position. the picture shows the game one tick late, at an even pace.
 *
 * what moves between two ticks: the camera and the entities (player, enemies, doors). mechanisms keep
 * their tick positions. a move farther than RENDER_BLEND_JUMP_PIXELS is a jump (respawn, room change,
 * a reused slot) and is drawn at its new place. */
#define RENDER_BLEND_JUMP_PIXELS 32

typedef struct RenderBlend
{
   DeceptusFixed entity_x[DECEPTUS_ENTITY_CAPACITY]; /* at the start of the latest tick */
   DeceptusFixed entity_y[DECEPTUS_ENTITY_CAPACITY];
   DeceptusI16 camera_x, camera_y;
   DeceptusFixed kept_x[DECEPTUS_ENTITY_CAPACITY]; /* the tick's own values while drawing */
   DeceptusFixed kept_y[DECEPTUS_ENTITY_CAPACITY];
   DeceptusI16 kept_camera_x, kept_camera_y;
   DeceptusU8 drawing;
} RenderBlend;

/* call before every tick, and once more after a room load so that nothing blends across rooms. */
void renderBlendCapture(RenderBlend* blend, const DeceptusEngine* engine);

/* fraction: 0..255/256 of a tick after the latest tick's start (pacingTickFraction). a display whose
 * frames fall on tick boundaries gains nothing and calls neither function. */
void renderBlendBegin(RenderBlend* blend, DeceptusEngine* engine, DeceptusU8 fraction);
void renderBlendEnd(RenderBlend* blend, DeceptusEngine* engine);

#endif
