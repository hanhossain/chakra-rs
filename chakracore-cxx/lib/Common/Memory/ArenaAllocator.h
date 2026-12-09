//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Memory/PageAllocator.h"
#include "Memory/MemoryTracking.h"
#include "DataStructures/SparseBitVector.h"

#include "Memory/Arena/ArenaAllocator.h"
#include "Memory/Arena/JitArenaAllocator.h"
#include "Memory/Arena/ArenaMemoryBlock.h"
#include "Memory/Arena/ArenaData.h"
#include "Memory/Arena/ArenaAllocatorBase.h"
#include "Memory/Arena/InPlaceFreeListPolicy.h"
#include "Memory/Arena/StandAloneFreeListPolicy.h"
#include "Memory/Arena/StdArenaAllocator.h"
#include "Memory/Arena/NoRecoverMemoryJitArenaAllocator.h"
#include "Memory/Arena/NoRecoverMemoryArenaAllocator.h"
#include "Memory/Arena/InlineCacheAllocatorInfo.h"
#include "Memory/Arena/InlineCacheFreeListPolicy.h"

namespace Memory
{
bool IsAll(byte* buffer, size_t size, byte c);

class InlineCacheAllocator : public InlineCacheAllocatorInfo, public ArenaAllocatorBase<InlineCacheAllocatorTraits>
{
#ifdef POLY_INLINE_CACHE_SIZE_STATS
private:
    size_t polyCacheAllocSize;
#endif

    bool hasUsedInlineCache;
    bool hasProtoOrStoreFieldInlineCache;

public:
    // Zeroing and freeing w/o leaking is not implemented for large objects
    static_assert(MaxObjectSize <= MaxSmallObjectSize);

    InlineCacheAllocator(const char16_t* name, PageAllocator * pageAllocator, void(*outOfMemoryFunc)(), void(*recoverMemoryFunc)() = JsUtil::ExternalApi::RecoverUnusedMemory) :
        ArenaAllocatorBase<InlineCacheAllocatorTraits>(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc), hasUsedInlineCache(false), hasProtoOrStoreFieldInlineCache(false)
#ifdef POLY_INLINE_CACHE_SIZE_STATS
        , polyCacheAllocSize(0)
#endif
#if DBG
        , verifiedAllZeroAndLockedDown(false)
#endif
    {}

    void SetHasUsedInlineCache(bool value)
    {
        hasUsedInlineCache = value;
#if DBG
        if (hasUsedInlineCache)
        {
            Unlock();
        }
#endif
    }
    bool GetHasUsedInlineCache() { return hasUsedInlineCache; }
    void SetHasProtoOrStoreFieldInlineCache(bool value) { hasProtoOrStoreFieldInlineCache = value; }
    bool GetHasProtoOrStoreFieldInlineCache() { return hasProtoOrStoreFieldInlineCache; }

    char * Alloc(size_t requestedBytes)
    {
        DebugOnly(Unlock());
        return AllocInternal(requestedBytes);
    }

    char * AllocZero(size_t nbytes)
    {
        char * buffer = Alloc(nbytes);
        memset(buffer, 0, nbytes);
#if DBG
        // Since we successfully allocated, we shouldn't have integer overflow here
        memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
        return buffer;
    }

#if DBG
    bool verifiedAllZeroAndLockedDown;
    ~InlineCacheAllocator();
    void CheckIsAllZero(bool lockdown); // lockdown means make the page read only so no need to do the check again
    void Unlock();
    void Free(void * buffer, size_t byteSize)
    {
        Unlock();
        ArenaAllocatorBase::Free(buffer, byteSize);
    }
#endif
    void ZeroAll();

    bool IsDeadWeakRef(Recycler* recycler, void* ptr);
    bool CacheHasDeadWeakRefs(Recycler* recycler, CacheLayout* cache);
    bool HasNoDeadWeakRefs(Recycler* recycler);
    void ClearCacheIfHasDeadWeakRefs(Recycler* recycler, CacheLayout* cache);
    void ClearCachesWithDeadWeakRefs(Recycler* recycler);

#ifdef POLY_INLINE_CACHE_SIZE_STATS
    size_t GetPolyInlineCacheSize() { return this->polyCacheAllocSize; }
    void LogPolyCacheAlloc(size_t size) { this->polyCacheAllocSize += size;  }
    void LogPolyCacheFree(size_t size) { this->polyCacheAllocSize -= size; }
#endif
};

#define CacheAllocatorTraits StandAloneFreeListPolicy

class CacheAllocator : public ArenaAllocatorBase<CacheAllocatorTraits>
{
public:
    CacheAllocator(const char16_t* name, PageAllocator * pageAllocator, void(*outOfMemoryFunc)()) :
        ArenaAllocatorBase<CacheAllocatorTraits>(name, pageAllocator, outOfMemoryFunc)
#if DBG
        , verifiedAllZeroAndLockedDown(false)
#endif
    {}

    char * Alloc(size_t requestedBytes)
    {
        DebugOnly(Unlock());
        return AllocInternal(requestedBytes);
    }

    char * AllocZero(size_t nbytes)
    {
        char * buffer = Alloc(nbytes);
        memset(buffer, 0, nbytes);
#if DBG
        // Since we successfully allocated, we shouldn't have integer overflow here
        memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
        return buffer;
    }

#if DBG
    bool verifiedAllZeroAndLockedDown;
    ~CacheAllocator();
    void CheckIsAllZero(bool lockdown);
    void Unlock();
    void Free(void * buffer, size_t byteSize)
    {
        Unlock();
        ArenaAllocatorBase::Free(buffer, byteSize);
    }
#endif

    void ZeroAll();
};

class RefCounted
{
    volatile int32_t refCount;

protected:
    RefCounted()
        : refCount(1)
    {
    }

    virtual ~RefCounted()
    {
    }

    void operator delete(void* p, size_t size)
    {
        HeapFree(p, size);
    }

public:
    uint32_t AddRef(void)
    {
        return static_cast<uint32_t>(InterlockedIncrement(&refCount));
    }

    uint32_t Release(void)
    {
        uint32_t refs = static_cast<uint32_t>(InterlockedDecrement(&refCount));

        if (0 == refs)
        {
            delete this;  // invokes overridden operator delete
        }

        return refs;
    }
};


class ReferencedArenaAdapter;

template<class T>
class WeakArenaReference
{
    ReferencedArenaAdapter* adapter;
    T* p;

public:
    WeakArenaReference(ReferencedArenaAdapter* _adapter,T* _p)
        : adapter(_adapter),
          p(_p)
    {
        adapter->AddRef();
    }

    ~WeakArenaReference()
    {
        adapter->Release();
        adapter = NULL;
    }

    T* GetStrongReference()
    {
        if(adapter->AddStrongReference())
        {
            return p;
        }
        else
        {
            return NULL;
        }
    }
    void ReleaseStrongReference()
    {
        adapter->ReleaseStrongReference();
    }
};

// This class enables WeakArenaReferences to track whether
// the arena has been deleted, and allows for extending
// the lifetime of the arena for StrongReferences
// Strong references should be short lived
class ReferencedArenaAdapter : public RefCounted
{
    std::recursive_mutex adapterLock;
    uint32_t strongRefCount;
    ArenaAllocator* arena;
    bool deleteFlag;

public:
    ~ReferencedArenaAdapter()
    {
        if (this->arena)
        {
            HeapDelete(this->arena);
        }
    }

    ReferencedArenaAdapter(ArenaAllocator* _arena)
        : RefCounted(),
          strongRefCount(0),
          arena(_arena),
          deleteFlag(false)
    { }

    bool AddStrongReference()
    {
        bool retval = false;
        adapterLock.lock();

        if (deleteFlag)
        {
            // Arena exists and is marked deleted, we must fail to acquire a new reference
            if (arena && 0 == strongRefCount)
            {
                // All strong references are gone, delete the arena
                HeapDelete(this->arena);
                this->arena = nullptr;
            }
        }
        else
        {
            // Succeed at acquiring a Strong Reference into the Arena
            strongRefCount++;
            retval = true;
        }

        adapterLock.unlock();

        return retval;
    }

    void ReleaseStrongReference()
    {
        adapterLock.lock();
        strongRefCount--;

        if (deleteFlag && this->arena && 0 == strongRefCount)
        {
            // All strong references are gone, delete the arena
            HeapDelete(this->arena);
            this->arena = NULL;
        }

        adapterLock.unlock();
    }

    void DeleteArena()
    {
        deleteFlag = true;
        if (adapterLock.try_lock())
        {
            if (0 == strongRefCount)
            {
                // All strong references are gone, delete the arena
                HeapDelete(this->arena);
                this->arena = NULL;
            }
            adapterLock.unlock();
        }
    }

    ArenaAllocator* Arena()
    {
        if (!deleteFlag)
        {
            return this->arena;
        }
        return NULL;
    }
};
}

//we don't need these for the ArenaAllocator
#if 0
inline void
operator delete(void * obj, ArenaAllocator * alloc, char * (ArenaAllocator::*AllocFunc)(size_t))
{
    alloc->Free(obj, (size_t)-1);
}

inline void
operator delete(void * obj, ArenaAllocator * alloc, char * (ArenaAllocator::*AllocFunc)(size_t), size_t plusSize)
{
    alloc->Free(obj, (size_t)-1);
}
#endif
