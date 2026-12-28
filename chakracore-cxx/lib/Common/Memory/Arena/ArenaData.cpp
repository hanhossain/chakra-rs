#include "ArenaData.h"

#include "ArenaMemoryBlock.h"

#include <cstddef>

namespace Memory {
ArenaData::ArenaData(PageAllocatorBase<VirtualAllocWrapper> *pageAllocator)
    : pageAllocator(pageAllocator), bigBlocks(nullptr), mallocBlocks(nullptr), fullBlocks(nullptr),
      cacheBlockCurrent(nullptr), lockBlockList(false) {}

ArenaData::ArenaData(ArenaData &&other) noexcept
    : bigBlocks(other.bigBlocks), fullBlocks(other.fullBlocks), mallocBlocks(other.mallocBlocks),
      pageAllocator(other.pageAllocator), cacheBlockCurrent(other.cacheBlockCurrent),
      lockBlockList(other.lockBlockList) {}

ArenaData &ArenaData::operator=(ArenaData &&other) noexcept {
    if (this == &other)
        return *this;
    bigBlocks = other.bigBlocks;
    other.bigBlocks = nullptr;
    fullBlocks = other.fullBlocks;
    other.fullBlocks = nullptr;
    mallocBlocks = other.mallocBlocks;
    other.mallocBlocks = nullptr;

    pageAllocator = other.pageAllocator;
    other.pageAllocator = nullptr;

    cacheBlockCurrent = other.cacheBlockCurrent;
    other.cacheBlockCurrent = nullptr;

    lockBlockList = other.lockBlockList;
    return *this;
}

BigBlock *ArenaData::GetBigBlocks(bool background) const {
    if (!background) {
        UpdateCacheBlock();
    }
    return bigBlocks;
}

BigBlock *ArenaData::GetFullBlocks() const { return fullBlocks; }

ArenaMemoryBlock *ArenaData::GetMemoryBlocks() const { return mallocBlocks; }

PageAllocatorBase<VirtualAllocWrapper> *ArenaData::GetPageAllocator() const { return pageAllocator; }

bool ArenaData::IsBlockListLocked() const { return lockBlockList; }

void ArenaData::SetLockBlockList(bool lock) { lockBlockList = lock; }

void ArenaData::UpdateCacheBlock() const {
    if (bigBlocks != nullptr) {
        std::size_t currentByte = (cacheBlockCurrent - bigBlocks->GetBytes());
        // Avoid writing to the page unnecessary, it might be write watched
        if (currentByte != bigBlocks->currentByte) {
            bigBlocks->currentByte = currentByte;
        }
    }
}
} // namespace Memory
