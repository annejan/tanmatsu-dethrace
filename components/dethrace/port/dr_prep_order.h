// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's model preparation (core/v1db/prepmesh.c) sorts a model's faces
// into groups by the address of their material. The order of the groups,
// and with it the order in which a model's faces are drawn, then follows
// the heap layout. Where faces meet at equal depth, the face drawn first or
// last gets the pixel. So the pictures of one race differ when malloc puts
// the materials elsewhere: on the badge the PSRAM layout changes from run
// to run with the music loader. On the PC, with every malloc padded by a
// few bytes (a different layout, the same game), the bench race's chain
// changed; with the ranks below it is the same for every padding.
//
// The game's collision code walks the same groups (ModelPickBox() in
// finteray.c collects a model's faces in group order, up to a maximum), so
// on the PC one heap layout also changed the race itself (docs/bench.md,
// "Heap layout").
//
// Here a face's material is ranked by the first face of the model that
// uses it. The groups are the same, in an order that comes from the model
// alone.
//
// Patched into prepmesh.c (components/dethrace/patches.cmake): the three
// comparisons of material pointers compare DR_FACE_RANK, and
// PrepareGroups() builds the ranks with DR_PREP_RANK() before it sorts.

#pragma once

#include <stdint.h>
#include <stdlib.h>

// prepmesh.c's own: the model being prepared (a tentative definition, the
// same as the one in prepmesh.c).
static br_model* compareModel;

static unsigned* dr_face_rank;
static unsigned  dr_face_rank_size;

static int dr_rank_compare(const void* a, const void* b) {
    const br_face* fa = compareModel->faces + *(const unsigned*)a;
    const br_face* fb = compareModel->faces + *(const unsigned*)b;
    if (fa->material != fb->material) {
        // Only to bring faces with the same material together: the order
        // of the runs does not matter.
        return (uintptr_t)fa->material > (uintptr_t)fb->material ? 1 : -1;
    }
    return *(const unsigned*)a > *(const unsigned*)b ? 1 : *(const unsigned*)a < *(const unsigned*)b ? -1 : 0;
}

// dr_face_rank[f]: the index of the first face of the model with face f's
// material. The buffer is kept (the shadow model is prepared every frame);
// its second half is the sorted face order.
static void dr_prep_rank(br_model* model) {
    const unsigned n = model->nfaces;
    if (n == 0) {
        return;
    }
    if (n > dr_face_rank_size) {
        free(dr_face_rank);
        dr_face_rank      = malloc(2 * (size_t)n * sizeof(*dr_face_rank));
        dr_face_rank_size = dr_face_rank != NULL ? n : 0;
        if (dr_face_rank == NULL) {
            BrFailure("dr_prep_rank: no memory for %u faces", n);
            return;
        }
    }
    unsigned* order = dr_face_rank + n;
    for (unsigned f = 0; f < n; f++) {
        order[f] = f;
    }
    compareModel = model;
    qsort(order, n, sizeof(*order), dr_rank_compare);
    for (unsigned i = 0, first = 0; i < n; i++) {
        if (i > 0 && model->faces[order[i]].material != model->faces[order[i - 1]].material) {
            first = i;
        }
        dr_face_rank[order[i]] = order[first];
    }
}

#define DR_PREP_RANK(model) dr_prep_rank(model);
// The rank of a face, by its pointer or by its index.
#define DR_FACE_RANK(fp) dr_face_rank[(fp) - compareModel->faces]
#define DR_FACE_RANK_I(f) dr_face_rank[f]
