#include "RecyclerHeapObjectInfo.h"

namespace Memory {

RecyclerHeapObjectInfo::RecyclerHeapObjectInfo()
    : m_address(NULL), m_recycler(NULL), m_heapBlock(NULL), m_attributes(NULL) {}

RecyclerHeapObjectInfo::RecyclerHeapObjectInfo(void *address, Recycler *recycler, HeapBlock *heapBlock,
                                               byte *attributes)
    : m_address(address), m_recycler(recycler), m_heapBlock(heapBlock), m_attributes(attributes) {}

void *RecyclerHeapObjectInfo::GetObjectAddress() const { return m_address; }

bool RecyclerHeapObjectInfo::IsPageHeapAlloc() const {
    return isUsingLargeHeapBlock && static_cast<LargeHeapBlock *>(m_heapBlock)->InPageHeapMode();
}

void RecyclerHeapObjectInfo::PageHeapLockPages() const {
    Assert(IsPageHeapAlloc());
    static_cast<LargeHeapBlock *>(m_heapBlock)->PageHeapLockPages();
}

bool RecyclerHeapObjectInfo::IsLeaf() const {
    if (isUsingLargeHeapBlock) {
        return (m_largeHeapBlockHeader->GetAttributes(m_recycler->Cookie) & LeafBit) != 0;
    }
    return ((*m_attributes & LeafBit) != 0 || this->m_heapBlock->IsLeafBlock());
}

bool RecyclerHeapObjectInfo::IsImplicitRoot() const {
    if (isUsingLargeHeapBlock) {
        return (m_largeHeapBlockHeader->GetAttributes(m_recycler->Cookie) & ImplicitRootBit) != 0;
    }
    return (*m_attributes & ImplicitRootBit) != 0;
}

bool RecyclerHeapObjectInfo::IsObjectMarked() const {
    Assert(m_recycler);
    return m_recycler->GetHeapBlockMap().IsMarked(m_address);
}

void RecyclerHeapObjectInfo::SetObjectMarked() {
    Assert(m_recycler);
    m_recycler->GetHeapBlockMap().SetMark(m_address);
}

ObjectInfoBits RecyclerHeapObjectInfo::GetAttributes() const {
    if (isUsingLargeHeapBlock) {
        return static_cast<ObjectInfoBits>(m_largeHeapBlockHeader->GetAttributes(m_recycler->Cookie));
    }
    return static_cast<ObjectInfoBits>(*m_attributes);
}

size_t RecyclerHeapObjectInfo::GetSize() const {
    Assert(m_heapBlock);

    size_t size;
    if (isUsingLargeHeapBlock) {
        size = m_largeHeapBlockHeader->objectSize;
    } else {
        // All small heap block types have the same layout for the object size field.
        size = static_cast<SmallHeapBlock *>(m_heapBlock)->GetObjectSize();
    }

#ifdef RECYCLER_MEMORY_VERIFY
    if (m_recycler->VerifyEnabled()) {
        size -= *reinterpret_cast<size_t *>(static_cast<char *>(m_address) + size - sizeof(size_t));
    }
#endif
    return size;
}

void RecyclerHeapObjectInfo::SetLargeHeapBlockHeader(LargeObjectHeader *largeHeapBlockHeader) {
    m_largeHeapBlockHeader = largeHeapBlockHeader;
    isUsingLargeHeapBlock = true;
}

bool RecyclerHeapObjectInfo::SetMemoryProfilerHasEnumerated() {
    Assert(m_heapBlock);
    if (isUsingLargeHeapBlock) {
        return SetMemoryProfilerHasEnumeratedForLargeHeapBlock();
    }
    bool wasMemoryProfilerOldObject = (*m_attributes & MemoryProfilerOldObjectBit) != 0;
    *m_attributes |= MemoryProfilerOldObjectBit;
    return wasMemoryProfilerOldObject;
}

bool RecyclerHeapObjectInfo::ClearImplicitRootBit() {
    // This can only be called on the main thread for non-finalizable block
    // As finalizable block requires that the bit not be change during concurrent mark
    // since the background thread change the NewTrackBit
    Assert(!m_heapBlock->IsAnyFinalizableBlock());

    Recycler *recycler = this->m_recycler;
    if (recycler->IsPageHeapEnabled() && recycler->ShouldCapturePageHeapFreeStack()) {
#ifdef STACK_BACK_TRACE
        if (this->isUsingLargeHeapBlock) {
            LargeHeapBlock *largeHeapBlock = static_cast<LargeHeapBlock *>(this->m_heapBlock);
            if (largeHeapBlock->InPageHeapMode()) {
                largeHeapBlock->CapturePageHeapFreeStack();
            }
        }
#endif
    }

    if (isUsingLargeHeapBlock) {
        return ClearImplicitRootBitsForLargeHeapBlock();
    }
    Assert(m_attributes);
    bool wasImplicitRoot = (*m_attributes & ImplicitRootBit) != 0;
    *m_attributes &= ~ImplicitRootBit;

    return wasImplicitRoot;
}

void RecyclerHeapObjectInfo::ExplicitFree() {
    if (*m_attributes == ObjectInfoBits::LeafBit) {
        m_recycler->ExplicitFreeLeaf(m_address, GetSize());
    } else {
        Assert(*m_attributes == ObjectInfoBits::NoBit);
        m_recycler->ExplicitFreeNonLeaf(m_address, GetSize());
    }
}

bool RecyclerHeapObjectInfo::ClearImplicitRootBitsForLargeHeapBlock() {
    Assert(m_largeHeapBlockHeader);
    byte attributes = m_largeHeapBlockHeader->GetAttributes(m_recycler->Cookie);
    bool wasImplicitRoot = (attributes & ImplicitRootBit) != 0;
    m_largeHeapBlockHeader->SetAttributes(m_recycler->Cookie, attributes & ~ImplicitRootBit);
    return wasImplicitRoot;
}

bool RecyclerHeapObjectInfo::SetMemoryProfilerHasEnumeratedForLargeHeapBlock() {
    Assert(m_largeHeapBlockHeader);
    byte attributes = m_largeHeapBlockHeader->GetAttributes(m_recycler->Cookie);
    bool wasMemoryProfilerOldObject = (attributes & MemoryProfilerOldObjectBit) != 0;
    m_largeHeapBlockHeader->SetAttributes(m_recycler->Cookie, attributes | MemoryProfilerOldObjectBit);
    return wasMemoryProfilerOldObject;
}
} // namespace Memory
