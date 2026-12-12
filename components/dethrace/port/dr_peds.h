// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// MungePedestrians() with fewer cache lines. Included by the patched
// dr_types.h (patches.cmake), in front of its structs.
//
// Every frame MungePedestrians() looks at every pedestrian of the track,
// about 1000 in race 0 (228 bytes each, 220 KB in PSRAM). Nearly all of
// them are far from the camera: the loop reads the actor pointer (byte
// 0x48), the actor's parent and the position (0x94 and 0x9c), and writes
// active = 0 (0x59). On the badge that is about 5% of the game core in a
// race (the build 35 profile), in the game logic before the frame's scenes,
// while core 1 has nothing to draw. Its instructions are few (on the PC
// about 13000 a frame for the whole loop): the time goes into cache
// misses, one or two 128-byte lines of the array for each pedestrian, and
// the write-back of the line that the store made dirty.
//
// Two changes, with the same values in memory at every point:
//  - the position comes right after the actor pointer (DR_PED_POS in front
//    of the murderer, DR_PED_OLD_POS in its old place), so the test reads
//    one line for most pedestrians. Only pedestrn.c reads the fields of
//    tPedestrian_data (others pass pointers), and the size stays 0xe4 on
//    the badge (port/dr_peds.c checks both);
//  - a far pedestrian's active flag is written only when it is not 0
//    already (DR_PED_FAR in pedestrn.c), so the line stays clean. Bench
//    option inactive=0 (dr_ped_always_store) writes it every frame, as
//    upstream.
//
// DR_PEDS_CHECK (PC): a hash of every field of every pedestrian, by name,
// after each MungePedestrians(), chained over the run (port/dr_peds.c). It
// does not depend on the layout, so a build with DR_PEDS_OLD_LAYOUT (the
// upstream layout) and inactive=0 gives upstream's chain to compare with.
// DR_PEDS_NEG, its negative control: the flag is never cleared.

#ifndef DR_PEDS_H
#define DR_PEDS_H

#ifdef DR_PEDS_OLD_LAYOUT
#define DR_PED_POS
#define DR_PED_OLD_POS br_vector3 pos
#else
#define DR_PED_POS     br_vector3 pos;
#define DR_PED_OLD_POS // the position moved up, next to the actor
#endif

extern int dr_ped_always_store;

#ifdef DR_PEDS_CHECK
extern unsigned long dr_peds_far_tests, dr_peds_far_set;
void                 dr_peds_frame(void);
#define DR_PEDS_COUNT(p) (dr_peds_far_tests++, dr_peds_far_set += (p)->active != 0),
#define DR_PEDS_FRAME()  dr_peds_frame();
#else
#define DR_PEDS_COUNT(p)
#define DR_PEDS_FRAME()
#endif

// In place of "the_pedestrian->active = 0" for a far pedestrian.
#ifdef DR_PEDS_NEG
#define DR_PED_FAR(p) (DR_PEDS_COUNT(p)(void)(p))
#else
#define DR_PED_FAR(p) \
    (DR_PEDS_COUNT(p)((dr_ped_always_store || (p)->active != 0) ? (void)((p)->active = 0) : (void)0))
#endif

#endif
