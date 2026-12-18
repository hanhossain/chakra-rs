#pragma once

namespace Memory {
// Dummy tag class to mark no write barrier value
struct _no_write_barrier_tag {};

// Dummy tag classes to mark yes/no write barrier policy
//
struct _write_barrier_policy {};

struct _no_write_barrier_policy {};
} // namespace Memory
