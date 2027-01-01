#pragma once

enum memory_stage { memory_stage_fine = 0, memory_stage_low, memory_stage_critical };

void memory_guard_init(void);

enum memory_stage memory_guard_poll(void);

int memory_guard_state_fits(void);

void memory_guard_mark_saved(void);

int memory_guard_saved(void);
