/* Panels, fields and buttons found in the pixels of a screen, for programs that draw their own
 * windows and tell the system nothing about what is in them. */
#pragma once
#include "../base.h"

#define PANEL_MAX 128
typedef struct {
    int count;
    int group_start, row_start; /* painted boxes, aligned groups, then form rows */
    RECT boxes[PANEL_MAX];
} PanelList;

typedef struct {
    const uint8_t *bits; /* 32bpp, top row first */
    int pitch, width, height;
    /* The pixels may go away while a thread is still looking: it asks before each short look,
     * and stops when the answer is false. NULL: they stay. */
    bool (*borrow)(void *arg);
    void (*give_back)(void *arg);
    void *arg;
    PanelList list; /* the result, in pixels of this picture; starts empty */
} PanelTile;

void panel_detect(PanelTile *tile);

static inline bool rect_holds(const RECT *outer, const RECT *inner)
{
    return outer->left <= inner->left && outer->top <= inner->top && outer->right >= inner->right &&
           outer->bottom >= inner->bottom;
}
