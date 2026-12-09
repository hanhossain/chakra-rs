#pragma once
#include <cstddef>

namespace Memory {

class PageAllocation;
struct BigBlock;

struct ArenaMemoryBlock {
    union {
        ArenaMemoryBlock *next;
        BigBlock *nextBigBlock;
    };
    size_t nbytes;

    char *GetBytes() const;
};

struct BigBlock : public ArenaMemoryBlock {
public:
    PageAllocation *allocation;
    std::size_t currentByte;

    char *GetBytes() const;
};
} // namespace Memory
