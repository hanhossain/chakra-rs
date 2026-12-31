#pragma once

namespace Memory {
class RecyclerHeapObjectInfo {
public:
    RecyclerHeapObjectInfo();
    RecyclerHeapObjectInfo(void *address, Recycler *recycler, HeapBlock *heapBlock, byte *attributes);
    void *GetObjectAddress() const;
    bool IsPageHeapAlloc() const;
    void PageHeapLockPages() const;
    bool IsLeaf() const;
    bool IsImplicitRoot() const;
    bool IsObjectMarked() const;
    void SetObjectMarked();
    ObjectInfoBits GetAttributes() const;
    size_t GetSize() const;
    void SetLargeHeapBlockHeader(LargeObjectHeader *largeHeapBlockHeader);
    bool SetMemoryProfilerHasEnumerated();
    bool ClearImplicitRootBit();
    void ExplicitFree();
    bool ClearImplicitRootBitsForLargeHeapBlock();
    bool SetMemoryProfilerHasEnumeratedForLargeHeapBlock();

private:
    void *m_address;
    Recycler *m_recycler;
    HeapBlock *m_heapBlock;

    union {
        byte *m_attributes;
        LargeObjectHeader *m_largeHeapBlockHeader;
    };

    bool isUsingLargeHeapBlock = false;
};
} // namespace Memory
