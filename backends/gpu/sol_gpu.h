/*
 * SolsticeSFG - Hardware GPU Command Stream Executor Interface (Phase 10.2)
 * SPDX-License-Identifier: Zlib OR MIT
 */

#ifndef SOL_GPU_H
#define SOL_GPU_H

#include "../sol_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sol_gpu sol_gpu_t;

sol_gpu_t *sol_gpu_create(sol_window_t *win);
void sol_gpu_destroy(sol_gpu_t *gpu);

bool sol_gpu_exec(sol_gpu_t *gpu, const sol_cmd_list_t *cmds, int32_t width, int32_t height);
void sol_gpu_present(sol_gpu_t *gpu, bool vsync);
const char *sol_gpu_adapter_name(const sol_gpu_t *gpu);

#ifdef __cplusplus
}
#endif

#endif /* SOL_GPU_H */
