// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Made by tools/gen_state_lists.py (400 random triangles for each triangle
// function). Do not edit.
// For each set-up: the fields of the set-up state that the drawing after
// it reads, as X(global, field, name). port/dr_pipe.c copies only these.
// DR_STATE_HAS_<set-up> 0: no list, the game task draws its triangles.

#define DR_STATE_HAS_TriangleSetup_Z 1
#define DR_STATE_LIST_TriangleSetup_Z(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(workspace, .colour, workspace_colour) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZI 1
#define DR_STATE_LIST_TriangleSetup_ZI(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_i, workspace_s_i) \
    X(workspace, .d_i_y_1, workspace_d_i_y_1) \
    X(workspace, .d_i_x, workspace_d_i_x) \
    X(workspace, .d_i_y_0, workspace_d_i_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZTI 1
#define DR_STATE_LIST_TriangleSetup_ZTI(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .shade_table, work_shade_table) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_i, workspace_s_i) \
    X(workspace, .d_i_y_1, workspace_d_i_y_1) \
    X(workspace, .d_i_x, workspace_d_i_x) \
    X(workspace, .d_i_y_0, workspace_d_i_y_0) \
    X(workspace, .s_u, workspace_s_u) \
    X(workspace, .d_u_y_1, workspace_d_u_y_1) \
    X(workspace, .d_u_x, workspace_d_u_x) \
    X(workspace, .d_u_y_0, workspace_d_u_y_0) \
    X(workspace, .s_v, workspace_s_v) \
    X(workspace, .d_v_y_1, workspace_d_v_y_1) \
    X(workspace, .d_v_x, workspace_d_v_x) \
    X(workspace, .d_v_y_0, workspace_d_v_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(workspace, .scratch1, workspace_scratch1) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZT 1
#define DR_STATE_LIST_TriangleSetup_ZT(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_u, workspace_s_u) \
    X(workspace, .d_u_y_1, workspace_d_u_y_1) \
    X(workspace, .d_u_x, workspace_d_u_x) \
    X(workspace, .d_u_y_0, workspace_d_u_y_0) \
    X(workspace, .s_v, workspace_s_v) \
    X(workspace, .d_v_y_1, workspace_d_v_y_1) \
    X(workspace, .d_v_x, workspace_d_v_x) \
    X(workspace, .d_v_y_0, workspace_d_v_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZT_ARBITRARY 1
#define DR_STATE_LIST_TriangleSetup_ZT_ARBITRARY(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .texture.size, work_texture_size) \
    X(work, .blend_table, work_blend_table) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(workspaceA, .su, workspaceA_su) \
    X(workspaceA, .dux, workspaceA_dux) \
    X(workspaceA, .duy1, workspaceA_duy1) \
    X(workspaceA, .duy0, workspaceA_duy0) \
    X(workspaceA, .sv, workspaceA_sv) \
    X(workspaceA, .dvy1, workspaceA_dvy1) \
    X(workspaceA, .dvy1c, workspaceA_dvy1c) \
    X(workspaceA, .dvy0, workspaceA_dvy0) \
    X(workspaceA, .dvy0c, workspaceA_dvy0c) \
    X(workspaceA, .dvxc, workspaceA_dvxc) \
    X(workspaceA, .dvx, workspaceA_dvx) \
    X(workspaceA, .svf, workspaceA_svf) \
    X(workspaceA, .dvxf, workspaceA_dvxf) \
    X(workspaceA, .dvy1f, workspaceA_dvy1f) \
    X(workspaceA, .dvy0f, workspaceA_dvy0f) \
    X(workspaceA, .uUpperBound, workspaceA_uUpperBound) \
    X(workspaceA, .vUpperBound, workspaceA_vUpperBound) \
    X(workspaceA, .flags, workspaceA_flags) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZTI_ARBITRARY 1
#define DR_STATE_LIST_TriangleSetup_ZTI_ARBITRARY(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .texture.size, work_texture_size) \
    X(work, .shade_table, work_shade_table) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_i, workspace_s_i) \
    X(workspace, .d_i_y_1, workspace_d_i_y_1) \
    X(workspace, .d_i_x, workspace_d_i_x) \
    X(workspace, .d_i_y_0, workspace_d_i_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(workspaceA, .su, workspaceA_su) \
    X(workspaceA, .dux, workspaceA_dux) \
    X(workspaceA, .duy1, workspaceA_duy1) \
    X(workspaceA, .duy0, workspaceA_duy0) \
    X(workspaceA, .sv, workspaceA_sv) \
    X(workspaceA, .dvy1, workspaceA_dvy1) \
    X(workspaceA, .dvy1c, workspaceA_dvy1c) \
    X(workspaceA, .dvy0, workspaceA_dvy0) \
    X(workspaceA, .dvy0c, workspaceA_dvy0c) \
    X(workspaceA, .dvxc, workspaceA_dvxc) \
    X(workspaceA, .dvx, workspaceA_dvx) \
    X(workspaceA, .svf, workspaceA_svf) \
    X(workspaceA, .dvxf, workspaceA_dvxf) \
    X(workspaceA, .dvy1f, workspaceA_dvy1f) \
    X(workspaceA, .dvy0f, workspaceA_dvy0f) \
    X(workspaceA, .uUpperBound, workspaceA_uUpperBound) \
    X(workspaceA, .vUpperBound, workspaceA_vUpperBound) \
    X(workspaceA, .flags, workspaceA_flags) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZPT 1
#define DR_STATE_LIST_TriangleSetup_ZPT(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .pu.current, work_pu_current) \
    X(work, .pu.d_nocarry, work_pu_d_nocarry) \
    X(work, .pu.grad_x, work_pu_grad_x) \
    X(work, .pv.current, work_pv_current) \
    X(work, .pv.d_nocarry, work_pv_d_nocarry) \
    X(work, .pv.grad_x, work_pv_grad_x) \
    X(work, .pq.current, work_pq_current) \
    X(work, .pq.d_carry, work_pq_d_carry) \
    X(work, .pq.d_nocarry, work_pq_d_nocarry) \
    X(work, .pq.grad_x, work_pq_grad_x) \
    X(work, .awsl.u_current, work_awsl_u_current) \
    X(work, .awsl.v_current, work_awsl_v_current) \
    X(work, .tsl.direction, work_tsl_direction) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_u, workspace_s_u) \
    X(workspace, .d_u_y_1, workspace_d_u_y_1) \
    X(workspace, .d_u_x, workspace_d_u_x) \
    X(workspace, .d_u_y_0, workspace_d_u_y_0) \
    X(workspace, .s_v, workspace_s_v) \
    X(workspace, .d_v_y_1, workspace_d_v_y_1) \
    X(workspace, .d_v_x, workspace_d_v_x) \
    X(workspace, .d_v_y_0, workspace_d_v_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top) \
    X(x86_state, .cf, x86_state_cf)

#define DR_STATE_HAS_TriangleSetup_ZPT_NOCHEAT 1
#define DR_STATE_LIST_TriangleSetup_ZPT_NOCHEAT(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .blend_table, work_blend_table) \
    X(work, .pu.current, work_pu_current) \
    X(work, .pu.d_nocarry, work_pu_d_nocarry) \
    X(work, .pu.grad_x, work_pu_grad_x) \
    X(work, .pv.current, work_pv_current) \
    X(work, .pv.d_nocarry, work_pv_d_nocarry) \
    X(work, .pv.grad_x, work_pv_grad_x) \
    X(work, .pq.current, work_pq_current) \
    X(work, .pq.d_carry, work_pq_d_carry) \
    X(work, .pq.d_nocarry, work_pq_d_nocarry) \
    X(work, .pq.grad_x, work_pq_grad_x) \
    X(work, .awsl.u_current, work_awsl_u_current) \
    X(work, .awsl.v_current, work_awsl_v_current) \
    X(work, .tsl.dest, work_tsl_dest) \
    X(work, .tsl.zdest, work_tsl_zdest) \
    X(work, .tsl.i, work_tsl_i) \
    X(work, .tsl.di, work_tsl_di) \
    X(work, .tsl.z, work_tsl_z) \
    X(work, .tsl.direction, work_tsl_direction) \
    X(work, .tsl.denominator, work_tsl_denominator) \
    X(work, .tsl.u_numerator, work_tsl_u_numerator) \
    X(work, .tsl.v_numerator, work_tsl_v_numerator) \
    X(work, .tsl.du_numerator, work_tsl_du_numerator) \
    X(work, .tsl.dv_numerator, work_tsl_dv_numerator) \
    X(work, .tsl.du_numerator_nocarry, work_tsl_du_numerator_nocarry) \
    X(work, .tsl.dv_numerator_nocarry, work_tsl_dv_numerator_nocarry) \
    X(work, .tsl.y, work_tsl_y) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top)

#define DR_STATE_HAS_TriangleSetup_ZPTI 1
#define DR_STATE_LIST_TriangleSetup_ZPTI(X) \
    X(work, .colour.base, work_colour_base) \
    X(work, .colour.stride_b, work_colour_stride_b) \
    X(work, .depth.base, work_depth_base) \
    X(work, .depth.stride_b, work_depth_stride_b) \
    X(work, .texture.base, work_texture_base) \
    X(work, .shade_table, work_shade_table) \
    X(work, .pu.current, work_pu_current) \
    X(work, .pu.d_nocarry, work_pu_d_nocarry) \
    X(work, .pu.grad_x, work_pu_grad_x) \
    X(work, .pv.current, work_pv_current) \
    X(work, .pv.d_nocarry, work_pv_d_nocarry) \
    X(work, .pv.grad_x, work_pv_grad_x) \
    X(work, .pq.current, work_pq_current) \
    X(work, .pq.d_carry, work_pq_d_carry) \
    X(work, .pq.d_nocarry, work_pq_d_nocarry) \
    X(work, .pq.grad_x, work_pq_grad_x) \
    X(work, .awsl.u_current, work_awsl_u_current) \
    X(work, .awsl.v_current, work_awsl_v_current) \
    X(work, .tsl.direction, work_tsl_direction) \
    X(workspace, .xm, workspace_xm) \
    X(workspace, .d_xm, workspace_d_xm) \
    X(workspace, .x1, workspace_x1) \
    X(workspace, .d_x1, workspace_d_x1) \
    X(workspace, .x2, workspace_x2) \
    X(workspace, .d_x2, workspace_d_x2) \
    X(workspace, .s_z, workspace_s_z) \
    X(workspace, .d_z_y_1, workspace_d_z_y_1) \
    X(workspace, .d_z_x, workspace_d_z_x) \
    X(workspace, .d_z_y_0, workspace_d_z_y_0) \
    X(workspace, .s_i, workspace_s_i) \
    X(workspace, .d_i_y_1, workspace_d_i_y_1) \
    X(workspace, .d_i_x, workspace_d_i_x) \
    X(workspace, .d_i_y_0, workspace_d_i_y_0) \
    X(workspace, .s_u, workspace_s_u) \
    X(workspace, .d_u_y_1, workspace_d_u_y_1) \
    X(workspace, .d_u_x, workspace_d_u_x) \
    X(workspace, .d_u_y_0, workspace_d_u_y_0) \
    X(workspace, .s_v, workspace_s_v) \
    X(workspace, .d_v_y_1, workspace_d_v_y_1) \
    X(workspace, .d_v_x, workspace_d_v_x) \
    X(workspace, .d_v_y_0, workspace_d_v_y_0) \
    X(workspace, .t_y, workspace_t_y) \
    X(workspace, .flip, workspace_flip) \
    X(workspace, .topCount, workspace_topCount) \
    X(workspace, .bottomCount, workspace_bottomCount) \
    X(workspace, .scratch1, workspace_scratch1) \
    X(x86_state, .x87_stack_top, x86_state_x87_stack_top) \
    X(x86_state, .cf, x86_state_cf)

#define DR_STATE_HAS_TriangleSetup_ZPTI_NOCHEAT 0
#define DR_STATE_LIST_TriangleSetup_ZPTI_NOCHEAT(X)
