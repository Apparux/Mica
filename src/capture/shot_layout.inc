/* Layout of the capture structures (Shot, Tile, ShotShow), shared by shot.S,
 * present.S, ov_*.S and C layout checks. Offsets and sizes in bytes;
 * <PREFIX>_BYTES is a structure's size. */
#pragma once

#define SHOT_MAX_TILES               16

/* Tile */
#define TILE_RC                      0
#define TILE_BITS                    16
#define TILE_PITCH                   24
#define TILE_SCALE                   28
#define TILE_TEX                     32
#define TILE_CTX                     40
#define TILE_GDI                     48
#define TILE_BYTES                   88

/* Shot */
#define SHOT_VX                      0
#define SHOT_VY                      4
#define SHOT_VW                      8
#define SHOT_VH                      12
#define SHOT_TILE                    16
#define SHOT_NTILE                   1424
#define SHOT_GAPS                    1428
#define SHOT_NDXGI                   1432
#define SHOT_GRAB_MS                 1440
#define SHOT_BYTES                   1448

/* ShotShow */
#define SHOW_HWND                    0
#define SHOW_X                       8
#define SHOW_Y                       12
#define SHOW_W                       16
#define SHOW_H                       20
#define SHOW_POKE                    24
#define SHOW_BYTES                   32
