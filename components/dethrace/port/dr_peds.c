// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The switch of port/dr_peds.h (bench option inactive=, port/dr_bench.c),
// the layout test, and the check mode DR_PEDS_CHECK (PC).

#include <stddef.h>
#include <stdint.h>

#include "brender.h"
#include "dr_types.h"

// 1: MungePedestrians() writes a far pedestrian's active flag every frame,
// as upstream. 0: only when it is not 0 already.
int dr_ped_always_store;

// The badge's layout: the size of upstream's struct, the position next to
// the actor pointer.
#if UINTPTR_MAX == 0xffffffffu && !defined(DR_PEDS_OLD_LAYOUT)
_Static_assert(sizeof(tPedestrian_data) == 0xe4, "tPedestrian_data changed size");
_Static_assert(offsetof(tPedestrian_data, pos) == offsetof(tPedestrian_data, actor) + 4,
               "the position is not next to the actor pointer");
#endif

#ifdef DR_PEDS_CHECK
// After each MungePedestrians() (DR_PEDS_FRAME() in the patched
// pedestrn.c): every field of every pedestrian, by name, into a hash, and
// the hashes into a chain. A pointer counts as "set or not"; the actor also
// as "under gDont_render_actor or not", the test the far loop makes. The
// report at exit gives the chain, the frames and the far pedestrians the
// loop saw, and how many of them still had their active flag set (the
// stores that inactive=1 keeps).

#include <stdio.h>
#include <stdlib.h>

#include "globvars.h"
#include "pedestrn.h"

unsigned long        dr_peds_far_tests, dr_peds_far_set;
static unsigned long frames;
static uint32_t      chain = 2166136261u;
static uint32_t      h;

static void mix(const void* p, size_t n) {
    const uint8_t* b = p;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ b[i]) * 16777619u;
    }
}

#define F(f) mix(&p->f, sizeof(p->f))
#define PTR(f)                       \
    do {                             \
        const uint8_t set = p->f != NULL; \
        mix(&set, 1);                \
    } while (0)

static void report(void) {
    fprintf(stderr, "peds check: %lu frames, chain %08x; %lu far tests, %lu with the flag set\n", frames,
            (unsigned)chain, dr_peds_far_tests, dr_peds_far_set);
}

void dr_peds_frame(void) {
    if (frames++ == 0) {
        atexit(report);
    }
    h = 2166136261u;
    mix(&gPed_count, sizeof(gPed_count));
    for (int i = 0; i < gPed_count; i++) {
        const tPedestrian_data* p = &gPedestrian_array[i];
        F(magic_number);
        F(height);
        F(jump_magnitude);
        F(car_to_ped);
        F(min_x);
        F(max_x);
        F(credits_value);
        F(hit_points);
        F(number_of_exploding_sounds);
        F(exploding_sounds);
        F(falling_sound);
        F(last_sound_action);
        F(killers_ID);
        F(width);
        F(height2);
        PTR(fate);
        PTR(actor);
        if (p->actor != NULL) {
            const uint8_t hidden = p->actor->parent == gDont_render_actor;
            mix(&hidden, 1);
        }
        F(murderer);
        PTR(instruction_list);
        PTR(action_list);
        F(ref_number);
        F(active);
        F(munged);
        F(collided_last_time);
        F(flipped);
        F(reverse_frames);
        F(sent_dead_message);
        F(image_index);
        F(number_of_actions);
        F(number_of_instructions);
        F(first_instruction);
        F(current_instruction);
        F(fatal_car_impact_action);
        F(non_fatal_car_impact_action);
        F(after_impact_action);
        F(fatal_ground_impact_action);
        F(non_fatal_ground_impact_action);
        F(giblets_action);
        F(current_sequence);
        F(current_action);
        F(current_action_mode);
        F(current_frame);
        F(number_of_sequences);
        F(done_initial);
        F(giblets_being_sat_upon);
        F(mid_air);
        F(instruction_direction);
        F(irreversable);
        F(frightened_of_us);
        F(cloned);
        F(current_speed);
        F(acceleration);
        F(spin_period);
        F(last_frame);
        F(last_action_change);
        F(last_sound_make);
        F(respawn_time);
        F(pos);
        F(direction);
        F(from_pos);
        F(to_pos);
        F(offset);
        F(falling_speed);
        PTR(last_special_volume);
        PTR(sequences);
        F(last_sound);
        PTR(colour_map);
    }
    chain = (chain ^ h) * 16777619u;
}
#endif
