#include "ArenaData.h"

#include "ArenaMemoryBlock.h"

#include <cstddef>

Memory::ArenaData::ArenaData(PageAllocator *pageAllocator)
    : pageAllocator(pageAllocator), bigBlocks(nullptr), mallocBlocks(nullptr), fullBlocks(nullptr),
      cacheBlockCurrent(nullptr), lockBlockList(false) {}

Memory::BigBlock *Memory::ArenaData::GetBigBlocks(bool background) const {
    if (!background) {
        UpdateCacheBlock();
    }
    return bigBlocks;
}
Memory::BigBlock *Memory::ArenaData::GetFullBlocks() const { return fullBlocks; }
Memory::ArenaMemoryBlock *Memory::ArenaData::GetMemoryBlocks() const { return mallocBlocks; }
Memory::PageAllocator *Memory::ArenaData::GetPageAllocator() const { return pageAllocator; }
bool Memory::ArenaData::IsBlockListLocked() const { return lockBlockList; }
void Memory::ArenaData::SetLockBlockList(bool lock) { lockBlockList = lock; }

void Memory::ArenaData::UpdateCacheBlock() const {
    if (bigBlocks != nullptr) {
        std::size_t currentByte = (cacheBlockCurrent - bigBlocks->GetBytes());
        // Avoid writing to the page unnecessary, it might be write watched
        if (currentByte != bigBlocks->currentByte) {
            bigBlocks->currentByte = currentByte;
        }
    }
}
