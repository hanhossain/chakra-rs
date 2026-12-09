#include "ArenaMemoryBlock.h"
char *Memory::ArenaMemoryBlock::GetBytes() const {
    return (reinterpret_cast<char *>(const_cast<ArenaMemoryBlock *>(this))) + sizeof(ArenaMemoryBlock);
}
char *Memory::BigBlock::GetBytes() const {
    return const_cast<char *>(reinterpret_cast<const char *>(this)) + sizeof(BigBlock);
}
