//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "Recycler.h"

#include "DataStructures/SimpleHashTable.h"
#include "Memory/AllocationPolicyManager.h"
#include "Memory/Arena/ArenaAllocator.h"
#include "Memory/Arena/ArenaMemoryBlock.h"
#include "Memory/AutoRestoreValue.h"
#include "Memory/DefaultRecyclerCollectionWrapper.h"
#include "Memory/DummyVTableObject.h"
#include "Memory/RecyclerCollectionWrapper.h"
#include "Memory/Verifier.h"
#include "RecyclerWeakReferenceRegion.h"

#include <print>

#include "Memory/RecyclerWatsonTelemetry.h"
#include "chakra/Logger.h"

#include <functional>
#include <memory>

#ifdef _M_AMD64
#include "Interface/amd64.h"
#endif

#ifdef _M_ARM
#include "Interface/arm.h"
#endif

#ifdef _M_ARM64
#include "Interface/arm64.h"
#endif

#include "Common/Tick.h"

/// Max size (in MB) in single allocation
constexpr size_t MaxSingleAllocSizeInMB = 2048;

/// Number of pages to reserve for the primary mark stack
/// This is the minimum number of pages to guarantee that a single heap block
/// can be rescanned in the worst possible case where every object in a heap block
/// in the smallest bucket needs to be rescanned
/// These many pages being reserved guarantees that in OOM Rescan, we can make progress
/// on every rescan iteration
/// We add one because there is a small amount of the page reserved for page pool metadata
/// so we need to allocate an additional page to be sure
/// Currently, this works out to 2 pages on 32-bit and 5 pages on 64-bit
/// NOTE: We have reduced the PageCount for small blocks to 1. This brought down the number of pages reserved for x64
/// from 5 to 2. This has not shown any adverse impact.
static constexpr int PrimaryMarkStackReservedPageCount =
    ((SmallAllocationBlockAttributes::PageCount * MarkContext::MarkCandidateSize) /
     SmallAllocationBlockAttributes::MinObjectSize) +
    1;

namespace Memory {
static void *GetStackBase();

template char *Recycler::AllocWithAttributesInlined<NoBit, false>(size_t size);
template char *Recycler::RealAlloc<NoBit, false>(HeapInfo *heap, size_t size);

namespace {
struct GuestArenaAllocator : public ArenaAllocator {
    GuestArenaAllocator(__in_z char16_t const *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator,
                        void (*outOfMemoryFunc)())
        : ArenaAllocator(name, pageAllocator, outOfMemoryFunc), pendingDelete(false) {}

    bool pendingDelete;
};

class SavedRegisterState {
public:
#if _M_ARM64
    static constexpr int NumRegistersToSave = 27;
#elif _M_AMD64
    static constexpr int NumRegistersToSave = 16;
#endif

    SavedRegisterState() { memset(registers, 0, sizeof(void *) * NumRegistersToSave); }

    void **GetRegisters() { return registers; }

    void *GetStackTop() {
        // By convention, our register-saving routine will always
        // save the stack pointer as the first item in the array
        return registers[0];
    }

private:
    void *registers[NumRegistersToSave]{};
};
} // namespace

class Recycler::RecyclerImpl {
    friend Recycler;
    ArenaAllocator client_tracked_object_allocator_;
    ArenaAllocator object_before_collect_callback_arena_;
    HeapBlockMap heap_block_map_;
    SimpleHashTable<void *, PinRecord, HeapAllocator, DefaultComparer, true, PrimePolicy> pinned_object_map_;
    WeakReferenceHashTable<PrimePolicy> weak_reference_map_;
    SList<RecyclerWeakReferenceRegion, HeapAllocator> weak_reference_region_list_;
    DListBase<GuestArenaAllocator> guest_arena_list_;
    // guest arenas are scanned for roots
    DListBase<ArenaData *> external_guest_arena_list_;

    // Page pools for markContexts
    PagePool mark_page_pool_;
    PagePool parallel_mark_page_pool1_;
    PagePool parallel_mark_page_pool2_;
    PagePool parallel_mark_page_pool3_;

    MarkContext mark_context_;

    // Contexts for parallel marking.
    // We support up to 4 way parallelism, main context + 3 additional parallel contexts.
    MarkContext parallel_mark_context1_;
    MarkContext parallel_mark_context2_;
    MarkContext parallel_mark_context3_;

    SavedRegisterState saved_thread_context_;
    RecyclerSweepManager recycler_sweep_manager_instance_;
    PageAllocatorBase<VirtualAllocWrapper> background_profiler_page_allocator_;
    DListBase<ArenaAllocator> background_profiler_arena_;

    // destruct auto_heap_ after background_profiler_page_allocator_;
    HeapInfoManager auto_heap_;

    JsUtil::BaseDictionary<void *, size_t, HeapAllocator, PrimeSizePolicy, RecyclerPointerComparer,
                           JsUtil::SimpleDictionaryEntry, JsUtil::AsymetricResizeLock>
        pending_write_barrier_block_map_;

    explicit RecyclerImpl(Recycler *recycler, ArenaAllocator client_tracked_object_allocator,
                          ArenaAllocator object_before_collect_callback_arena, Js::ConfigFlagsTable &config_flags_table,
                          AllocationPolicyManager *policy_manager, IdleDecommitPageAllocator *page_allocator)
        : client_tracked_object_allocator_(std::move(client_tracked_object_allocator)),
          object_before_collect_callback_arena_(std::move(object_before_collect_callback_arena)),
          pinned_object_map_(1024, HeapAllocator::GetNoMemProtectInstance()),
          weak_reference_map_(1024, HeapAllocator::GetNoMemProtectInstance()),
          weak_reference_region_list_(HeapAllocator::GetNoMemProtectInstance()), mark_page_pool_(config_flags_table),
          parallel_mark_page_pool1_(config_flags_table), parallel_mark_page_pool2_(config_flags_table),
          parallel_mark_page_pool3_(config_flags_table), mark_context_(recycler, &mark_page_pool_),
          parallel_mark_context1_(recycler, &parallel_mark_page_pool1_),
          parallel_mark_context2_(recycler, &parallel_mark_page_pool2_),
          parallel_mark_context3_(recycler, &parallel_mark_page_pool3_), recycler_sweep_manager_instance_(),
          background_profiler_page_allocator_(nullptr, config_flags_table, PageAllocatorType_GCThread),
          auto_heap_(policy_manager, config_flags_table, page_allocator),
          pending_write_barrier_block_map_(&HeapAllocator::Instance) {}
};

class Recycler::AutoSwitchCollectionStates {
public:
    AutoSwitchCollectionStates(Recycler *recycler, CollectionState entryState, CollectionState exitState)
        : _recycler(recycler), _exitState(exitState) {
        _recycler->SetCollectionState(entryState);
    }

    ~AutoSwitchCollectionStates() { _recycler->SetCollectionState(_exitState); }

private:
    Recycler *_recycler;
    CollectionState _exitState;
};

Recycler::Recycler(AllocationPolicyManager *policyManager, IdleDecommitPageAllocator *pageAllocator,
                   void (*outOfMemoryFunc)(), Js::ConfigFlagsTable &configFlagsTable)
    : impl_(new RecyclerImpl(this, ArenaAllocator{u"CTO-List", pageAllocator, Js::Throw::OutOfMemory},
                             ArenaAllocator{u"BeforeCollect-List", pageAllocator, Js::Throw::OutOfMemory},
                             configFlagsTable, policyManager, pageAllocator)),
      collectionState(CollectionStateNotCollecting, nullptr), recyclerFlagsTable(configFlagsTable),
      outOfMemoryFunc(outOfMemoryFunc), recyclerSweepManager(nullptr), inEndMarkOnLowMemory(false),
      enableScanInteriorPointers(false), enableScanImplicitRoots(false), disableCollectOnAllocationHeuristics(false),
      skipStack(false), backgroundFinishMarkCount(0), hasPendingUnpinnedObject(false),
      hasPendingConcurrentFindRoot(false), queueTrackedObject(false),
      enableConcurrentMark(false), // Default to non-concurrent
      enableParallelMark(false), enableConcurrentSweep(false), concurrentThread(NULL), concurrentWorkReadyEvent(NULL),
      concurrentWorkDoneEvent(NULL), parallelThread1(this, &Recycler::ParallelWorkFunc<0>),
      parallelThread2(this, &Recycler::ParallelWorkFunc<1>), priorityBoost(false), isAborting(false),
#if DBG
      concurrentThreadExited(true), isProcessingTrackedObjects(false), hasIncompleteDoCollect(false),
      isConcurrentGCOnIdle(false), isFinishGCOnIdle(false),
#endif
      concurrentIdleDecommitEvent(nullptr),
#if DBG
      isExternalStackSkippingGC(false), isProcessingRescan(false),
#endif
      inPartialCollectMode(false), scanPinnedObjectMap(false), partialUncollectedAllocBytes(0),
      uncollectedNewPageCountPartialCollect(static_cast<size_t>(-1)), partialConcurrentNextCollection(false),
#if defined(RECYCLER_DUMP_OBJECT_GRAPH)
      isPrimaryMarkContextInitialized(false),
#endif
      allowDispose(false), inDisposeWrapper(false), hasDisposableObject(false), hasNativeGCHost(false),
      needExternalWrapperTracing(false), tickCountNextDispose(0), transientPinnedObject(nullptr),
      weakReferenceCleanupId(0), collectionWrapper(&DefaultRecyclerCollectionWrapper::Instance), isScriptActive(false),
      isInScript(false), isShuttingDown(false), inExhaustiveCollection(false), hasExhaustiveCandidate(false),
      inDecommitNowCollection(false), inCacheCleanupCollection(false), hasPendingDeleteGuestArena(false),
      needOOMRescan(false), hasBackgroundFinishPartial(false), decommitOnFinish(false)
#ifdef PROFILE_EXEC
      ,
      profiler(nullptr), backgroundProfiler(nullptr)
#endif
#ifdef RECYCLER_DUMP_OBJECT_GRAPH
      ,
      objectGraphDumper(nullptr), dumpObjectOnceOnCollect(false)
#endif
      ,
      isPageHeapEnabled(false), capturePageHeapAllocStack(false), capturePageHeapFreeStack(false),
      objectBeforeCollectCallbackList(nullptr), objectBeforeCollectCallbackState(ObjectBeforeCollectCallback_None) {

#ifdef RECYCLER_MEMORY_VERIFY
    verifyEnabled = GetRecyclerFlagsTable().IsEnabled(Js::RecyclerVerifyFlag);
    if (verifyEnabled) {
        impl_->auto_heap_.EnableVerify();
    }
#endif

#ifdef RECYCLER_NO_PAGE_REUSE
    if (GetRecyclerFlagsTable().RecyclerNoPageReuse) {
        impl_->auto_heap_.DisablePageReuse();
    }
#endif

    this->inDispose = false;

#if DBG
    this->heapBlockCount = 0;
    this->disableThreadAccessCheck = false;
    this->disableConcurrentThreadExitedCheck = false;
#endif
#if DBG || defined RECYCLER_TRACE
    this->collectionCount = 0;
#endif
#if DBG || defined(RECYCLER_STATS)
    isForceSweeping = false;
#endif
#ifdef RECYCLER_FINALIZE_CHECK
    collectionStats.finalizeCount = 0;
#endif
#if DBG_DUMP
    forceTraceMark = false;
#endif
    isHeapEnumInProgress = false;
    isCollectionDisabled = false;
#if DBG
    allowAllocationDuringRenentrance = false;
    allowAllocationDuringHeapEnum = false;
#endif
    ScheduleNextCollection();
    constexpr size_t maxMarkStackPageCount = -1;

    // recycler requires at least Recycler::PrimaryMarkStackReservedPageCount to function properly for the main mark
    // context
    impl_->mark_context_.SetMaxPageCount(
        std::max(maxMarkStackPageCount, static_cast<size_t>(PrimaryMarkStackReservedPageCount)));
    impl_->parallel_mark_context1_.SetMaxPageCount(maxMarkStackPageCount);
    impl_->parallel_mark_context2_.SetMaxPageCount(maxMarkStackPageCount);
    impl_->parallel_mark_context3_.SetMaxPageCount(maxMarkStackPageCount);
}

#if DBG
void Recycler::SetDisableThreadAccessCheck() {
    impl_->auto_heap_.SetDisableThreadAccessCheck();
    disableThreadAccessCheck = true;
}
#endif

void Recycler::SetMemProtectMode() {
    this->enableScanInteriorPointers = true;
    this->enableScanImplicitRoots = true;
    this->disableCollectOnAllocationHeuristics = true;
#ifdef RECYCLER_STRESS
    this->recyclerStress = false;
#endif
}

void Recycler::LogMemProtectHeapSize(bool fromGC) { Assert(IsMemProtectMode()); }

#if DBG
void Recycler::SetDisableConcurrentThreadExitedCheck() {
    disableConcurrentThreadExitedCheck = true;
#ifdef RECYCLER_STRESS
    this->recyclerStress = false;
#endif
}
#endif

#if DBG
void Recycler::ResetThreadId() {
    impl_->auto_heap_.ResetThreadId();
    if (this->IsConcurrentEnabled()) {
        impl_->mark_context_.GetPageAllocator()->ClearConcurrentThreadId();
    }
#if defined(DBG) && defined(PROFILE_EXEC)
    impl_->background_profiler_page_allocator_.ClearConcurrentThreadId();
#endif
}
#endif

Recycler::~Recycler() {
    Assert(!this->isAborting);
#if DBG
    recyclerListLock.lock();
    if (recyclerList == this) {
        recyclerList = this->next;
    } else if (recyclerList) {
        Recycler *list = recyclerList;
        while (list->next != this) {
            list = list->next;
        }
        list->next = this->next;
    }
    recyclerListLock.unlock();
#endif

    // Stop any further collection
    this->isShuttingDown = true;

#if DBG
    this->ResetThreadId();
#endif

    ClearObjectBeforeCollectCallbacks();

#ifdef RECYCLER_DUMP_OBJECT_GRAPH
    if (GetRecyclerFlagsTable().DumpObjectGraphOnExit) {
        // Always skip stack here, as we may be running the dtor on another thread.
        RecyclerObjectGraphDumper::Param param = {0};
        param.skipStack = true;
        this->DumpObjectGraph(&param);
    }
#endif

    Assert(concurrentThread == nullptr);

    // We only sometime clean up the state after abort concurrent to not collection
    // Still need to delete heap block that is held by the recyclerSweep
    if (recyclerSweepManager != nullptr) {
        recyclerSweepManager->ShutdownCleanup();
        recyclerSweepManager = nullptr;
    }

    impl_->auto_heap_.Close();

    impl_->mark_context_.Release();
    impl_->parallel_mark_context1_.Release();
    impl_->parallel_mark_context2_.Release();
    impl_->parallel_mark_context3_.Release();

    // Clean up the weak reference map so that
    // objects being finalized can safely refer to weak references
    // (this could otherwise become a problem for weak references held
    // to large objects since their block would be destroyed before
    // the finalizer was run)
    // When the recycler is shutting down, all objects are going to be reclaimed
    // so null out the weak references so that anyone relying on weak
    // references simply thinks the object has been reclaimed
    impl_->weak_reference_map_.Map([](RecyclerWeakReferenceBase *weakRef) -> bool {
        weakRef->strongRef = nullptr;

        // Put in a dummy heap block so that we can still do the isPendingConcurrentSweep check first.
        weakRef->strongRefHeapBlock = &CollectedRecyclerWeakRefHeapBlock::Instance;

        // Remove
        return false;
    });

    clientTrackedObjectList.Clear(&this->impl_->client_tracked_object_allocator_);

#if DBG
    // Disable idle decommit asserts
    impl_->auto_heap_.ShutdownIdleDecommit();
#endif
    Assert(this->collectionState == CollectionStateExit || this->collectionState == CollectionStateNotCollecting);
    Assert(this->disableConcurrentThreadExitedCheck || this->concurrentThreadExited == true);
}

void Recycler::RootAddRef(void *obj, uint *count) {
    Assert(this->IsValidObject(obj));

    if (transientPinnedObject) {
        PinRecord &refCount = impl_->pinned_object_map_.GetReference(transientPinnedObject);
        ++refCount;
        if (refCount == 1) {
            this->scanPinnedObjectMap = true;
        }
    }

    if (count != nullptr) {
        PinRecord *refCount = impl_->pinned_object_map_.TryGetReference(obj);
        *count = (refCount != nullptr) ? (*refCount + 1) : 1;
    }

    transientPinnedObject = obj;
}

void Recycler::RootRelease(void *obj, uint *count) {
    Assert(this->IsValidObject(obj));

    if (transientPinnedObject == obj) {
        transientPinnedObject = nullptr;

        if (count != nullptr) {
            PinRecord *refCount = impl_->pinned_object_map_.TryGetReference(obj);
            *count = (refCount != nullptr) ? *refCount : 0;
        }
    } else {
        PinRecord *refCount = impl_->pinned_object_map_.TryGetReference(obj);
        if (refCount == nullptr) {
            if (count != nullptr) {
                *count = static_cast<uint>(-1);
            }
            // REVIEW: throw if not found
            Assert(false);
            return;
        }

        uint newRefCount = (--(*refCount));

        if (count != nullptr) {
            *count = newRefCount;
        }

        if (newRefCount != 0) {
            return;
        }
        // Don't delete the entry if we are in concurrent find root state
        // We will delete it later on in-thread find root
        if (this->hasPendingConcurrentFindRoot) {
            this->hasPendingUnpinnedObject = true;
        } else {
            impl_->pinned_object_map_.Remove(obj);
        }
    }

    // Any time a root is removed during a GC, it indicates that an exhaustive
    // collection is likely going to have work to do so trigger an exhaustive
    // candidate GC to indicate this fact
    this->CollectNow<CollectExhaustiveCandidate>();
}
#if DBG
Recycler *Recycler::recyclerList = nullptr;
std::recursive_mutex Recycler::recyclerListLock;
#endif

void Recycler::Initialize(const bool forceInThread, const bool deferThreadStartup,
                          PageHeapMode pageheapmode, bool captureAllocCallStack, bool captureFreeCallStack) {
    this->disableCollection = CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::RecyclerPhase);
    this->skipStack = false;

    this->enablePartialCollect = !CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::PartialCollectPhase);

#if DBG || DBG_DUMP || defined(RECYCLER_TRACE)
    mainThreadId = GetCurrentThreadContextId();
#endif

#ifdef RECYCLER_TRACE
    collectionParam.domCollect = false;
#endif

#if defined(RECYCLER_MEMORY_VERIFY) || defined(MEMSPECT_TRACKING)
    bool dontNeedDetailedTracking = false;

#if defined(RECYCLER_MEMORY_VERIFY)
    dontNeedDetailedTracking = dontNeedDetailedTracking || !this->verifyEnabled;
#endif

    // If we need detailed tracking we force allocation fast path in the JIT to fail and go to the helper, so there is
    // no need for the TrackNativeAllocatedMemoryBlock callback.
    if (dontNeedDetailedTracking) {
        impl_->auto_heap_.Initialize(this, TrackNativeAllocatedMemoryBlock, pageheapmode, captureAllocCallStack,
                            captureFreeCallStack);
    } else {
        impl_->auto_heap_.Initialize(this, pageheapmode, captureAllocCallStack, captureFreeCallStack);
    }
#else
    impl_->auto_heap_.Initialize(this, pageheapmode, captureAllocCallStack, captureFreeCallStack);
#endif

    impl_->mark_context_.Init(PrimaryMarkStackReservedPageCount);

#if defined(RECYCLER_DUMP_OBJECT_GRAPH)
    isPrimaryMarkContextInitialized = true;
#endif

    isPageHeapEnabled = impl_->auto_heap_.IsPageHeapEnabled();
    if (IsPageHeapEnabled()) {
        capturePageHeapAllocStack = impl_->auto_heap_.DoCaptureAllocCallStack();
        capturePageHeapFreeStack = impl_->auto_heap_.DoCaptureFreeCallStack();
    }

#ifdef RECYCLER_STRESS
    this->recyclerStress = GetRecyclerFlagsTable().RecyclerStress;
#endif

    // Default to non-concurrent
    uint numProcs = AutoSystemInfo::Data.GetNumberOfPhysicalProcessors();
    this->maxParallelism =
        (numProcs > 4) || CUSTOM_PHASE_FORCE1(GetRecyclerFlagsTable(), Js::ParallelMarkPhase) ? 4 : numProcs;

    if (forceInThread) {
        // Requested a non-concurrent recycler
        this->disableConcurrent = true;
    } else if (CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ConcurrentCollectPhase)) {
        // Concurrent collection disabled
        this->disableConcurrent = true;
    } else if (CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ConcurrentMarkPhase) &&
               CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ParallelMarkPhase) &&
               CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ConcurrentSweepPhase)) {
        // All concurrent collection phases disabled
        this->disableConcurrent = true;
    } else {
        this->disableConcurrent = false;

        if (deferThreadStartup || EnableConcurrent(false)) {
        }
    }

#if DBG
    recyclerListLock.lock();
    this->next = recyclerList;
    recyclerList = this;
    recyclerListLock.unlock();
#endif
}

BOOL Recycler::CollectionInProgress() const { return collectionState != CollectionStateNotCollecting; }

BOOL Recycler::IsExiting() const { return (collectionState == Collection_Exit); }

BOOL Recycler::IsSweeping() const { return ((collectionState & Collection_Sweep) == Collection_Sweep); }

void Recycler::SetIsScriptActive(bool isScriptActive) {
    Assert(this->isInScript);
    Assert(this->isScriptActive != isScriptActive);
    this->isScriptActive = isScriptActive;
    if (isScriptActive) {
        this->tickCountNextDispose = ::GetTickCount() + RecyclerHeuristic::TickCountFinishCollection;
    }
}

void Recycler::SetIsInScript(bool isInScript) {
    Assert(this->isInScript != isInScript);
    this->isInScript = isInScript;
}

bool Recycler::HasNativeGCHost() const { return this->hasNativeGCHost; }

void Recycler::SetHasNativeGCHost() { this->hasNativeGCHost = true; }

void Recycler::SetNeedExternalWrapperTracing() { this->needExternalWrapperTracing = true; }

void Recycler::ClearNeedExternalWrapperTracing() { this->needExternalWrapperTracing = false; }

bool Recycler::NeedOOMRescan() const { return this->needOOMRescan; }

void Recycler::SetNeedOOMRescan() { this->needOOMRescan = true; }

void Recycler::ClearNeedOOMRescan() {
    this->needOOMRescan = false;
    impl_->mark_context_.GetPageAllocator()->ResetDisableAllocationOutOfMemory();
    impl_->parallel_mark_context1_.GetPageAllocator()->ResetDisableAllocationOutOfMemory();
    impl_->parallel_mark_context2_.GetPageAllocator()->ResetDisableAllocationOutOfMemory();
    impl_->parallel_mark_context3_.GetPageAllocator()->ResetDisableAllocationOutOfMemory();
}

bool Recycler::IsMemProtectMode() { return this->enableScanImplicitRoots; }

size_t Recycler::GetUsedBytes() { return impl_->auto_heap_.GetUsedBytes(); }

#if DBG
BOOL Recycler::IsFreeObject(void *candidate) {
    HeapBlock *heapBlock = this->FindHeapBlock(candidate);
    if (heapBlock != NULL) {
        return heapBlock->IsFreeObject(candidate);
    }
    return false;
}
#endif

BOOL Recycler::IsValidObject(void *candidate, size_t minimumSize) {
    HeapBlock *heapBlock = this->FindHeapBlock(candidate);
    if (heapBlock != NULL) {
        return heapBlock->IsValidObject(candidate) &&
            (minimumSize == 0 || heapBlock->GetObjectSize(candidate) >= minimumSize);
    }

    return false;
}

void Recycler::Prime() {
    if (GetRecyclerFlagsTable().IsEnabled(Js::ForceFragmentAddressSpaceFlag)) {
        // Never prime the recycler if we are forced to fragment address space
        return;
    }
    impl_->auto_heap_.Prime();
}

void Recycler::AddExternalMemoryUsage(size_t size) {
    this->impl_->auto_heap_.uncollectedAllocBytes += size;
    this->impl_->auto_heap_.uncollectedExternalBytes += size;
    // Generally normal GC can cleanup the uncollectedAllocBytes. But if external components
    // do fast large allocations in a row, normal GC might not kick in. Let's force the GC
    // here if we need to collect anyhow.
    CollectNow<CollectOnAllocation>();
}

bool Recycler::RequestExternalMemoryAllocation(size_t size) {
    AllocationPolicyManager *allocationPolicyManager = impl_->auto_heap_.GetAllocationPolicyManager();
    return !allocationPolicyManager || allocationPolicyManager->RequestAlloc(size);
}

void Recycler::ReportExternalMemoryFailure(size_t size) {
    AllocationPolicyManager *allocationPolicyManager = impl_->auto_heap_.GetAllocationPolicyManager();
    if (allocationPolicyManager) {
        allocationPolicyManager->ReportFailure(size);
    }
}

void Recycler::ReportExternalMemoryFree(size_t size) {
    AllocationPolicyManager *allocationPolicyManager = impl_->auto_heap_.GetAllocationPolicyManager();
    if (allocationPolicyManager) {
        allocationPolicyManager->ReportFree(size);
    }
}

char *Recycler::Alloc(size_t size) { return AllocWithAttributes<WithBarrierBit, false>(size); }

char *Recycler::AllocInlined(size_t size) { return AllocWithAttributesInlined<WithBarrierBit, false>(size); }

char *Recycler::AllocZero(size_t size) { return AllocZeroWithAttributes<WithBarrierBit, false>(size); }

char *Recycler::AllocZeroInlined(size_t size) { return AllocZeroWithAttributesInlined<WithBarrierBit, false>(size); }

char *Recycler::AllocFinalized(size_t size) {
    return AllocWithAttributes<FinalizableWithBarrierObjectBits, false>(size);
}

char *Recycler::AllocFinalizedInlined(size_t size) {
    return AllocWithAttributesInlined<FinalizableWithBarrierObjectBits, false>(size);
}

char *Recycler::AllocTracked(size_t size) {
    return AllocWithAttributes<ClientTrackableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocTrackedInlined(size_t size) {
    return AllocWithAttributesInlined<ClientTrackableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocFinalizedClientTracked(size_t size) {
    return AllocWithAttributes<ClientTrackableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocFinalizedClientTrackedInlined(size_t size) {
    return AllocWithAttributesInlined<ClientTrackableObjectWithBarrierBits, false>(size);
}

#ifdef RECYCLER_WRITE_BARRIER_ALLOC
char *Recycler::AllocWithBarrier(size_t size) { return AllocWithAttributes<WithBarrierBit, false>(size); }

char *Recycler::AllocWithBarrierInlined(size_t size) { return AllocWithAttributesInlined<WithBarrierBit, false>(size); }

char *Recycler::AllocZeroWithBarrier(size_t size) { return AllocZeroWithAttributes<WithBarrierBit, false>(size); }

char *Recycler::AllocZeroWithBarrierInlined(size_t size) {
    return AllocZeroWithAttributesInlined<WithBarrierBit, false>(size);
}

char *Recycler::AllocFinalizedWithBarrier(size_t size) {
    return AllocWithAttributes<FinalizableWithBarrierObjectBits, false>(size);
}

char *Recycler::AllocFinalizedWithBarrierInlined(size_t size) {
    return AllocWithAttributesInlined<FinalizableWithBarrierObjectBits, false>(size);
}

char *Recycler::AllocTrackedWithBarrier(size_t size) {
    return AllocWithAttributes<ClientTrackableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocTrackedWithBarrierInlined(size_t size) {
    return AllocWithAttributesInlined<ClientTrackableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocFinalizedClientTrackedWithBarrier(size_t size) {
    return AllocWithAttributes<ClientFinalizableObjectWithBarrierBits, false>(size);
}

char *Recycler::AllocFinalizedClientTrackedWithBarrierInlined(size_t size) {
    return AllocWithAttributesInlined<ClientFinalizableObjectWithBarrierBits, false>(size);
}
#endif
char *Recycler::AllocLeaf(size_t size) { return AllocWithAttributes<LeafBit, false>(size); }

char *Recycler::AllocLeafInlined(size_t size) { return AllocWithAttributesInlined<LeafBit, false>(size); }

char *Recycler::AllocFinalizedLeaf(size_t size) { return AllocWithAttributes<FinalizableLeafBits, false>(size); }

char *Recycler::AllocFinalizedLeafInlined(size_t size) {
    return AllocWithAttributesInlined<FinalizableLeafBits, false>(size);
}

char *Recycler::AllocTrackedLeaf(size_t size) { return AllocWithAttributes<ClientTrackableLeafBits, false>(size); }

char *Recycler::AllocTrackedLeafInlined(size_t size) {
    return AllocWithAttributesInlined<ClientTrackableLeafBits, false>(size);
}

char *Recycler::AllocLeafZero(size_t size) { return AllocZeroWithAttributes<LeafBit, false>(size); }

char *Recycler::AllocLeafZeroInlined(size_t size) { return AllocZeroWithAttributesInlined<LeafBit, false>(size); }

char *Recycler::AllocZeroTrackedLeaf(size_t size) {
    return AllocZeroWithAttributes<ClientTrackableLeafBits, false>(size);
}

char *Recycler::AllocZeroTrackedLeafInlined(size_t size) {
    return AllocZeroWithAttributesInlined<ClientTrackableLeafBits, false>(size);
}

char *Recycler::NoThrowAllocImplicitRootLeaf(size_t size) {
    return AllocZeroWithAttributes<ImplicitRootLeafBits, true>(size);
}

char *Recycler::NoThrowAllocImplicitRootLeafInlined(size_t size) {
    return AllocZeroWithAttributesInlined<ImplicitRootLeafBits, true>(size);
}

char *Recycler::NoThrowAllocImplicitRoot(size_t size) { return AllocZeroWithAttributes<ImplicitRootBit, true>(size); }

char *Recycler::NoThrowAllocImplicitRootInlined(size_t size) {
    return AllocZeroWithAttributesInlined<ImplicitRootBit, true>(size);
}

template <ObjectInfoBits attributes>
char *Recycler::GetAddressOfAllocator(size_t sizeCat) {
    Assert(HeapInfo::IsAlignedSmallObjectSize(sizeCat));
    return reinterpret_cast<char *>(
        this->GetHeapInfo()
            ->template GetBucket<static_cast<ObjectInfoBits>(attributes & GetBlockTypeBitMask)>(sizeCat)
            .GetAllocator());
}

template <ObjectInfoBits attributes>
uint32_t Recycler::GetEndAddressOffset(size_t sizeCat) {
    Assert(HeapInfo::IsAlignedSmallObjectSize(sizeCat));
    return this->GetHeapInfo()
        ->template GetBucket<static_cast<ObjectInfoBits>(attributes & GetBlockTypeBitMask)>(sizeCat)
        .GetAllocator()
        ->GetEndAddressOffset();
}

template <ObjectInfoBits attributes>
uint32_t Recycler::GetFreeObjectListOffset(size_t sizeCat) {
    Assert(HeapInfo::IsAlignedSmallObjectSize(sizeCat));
    return this->GetHeapInfo()
        ->template GetBucket<static_cast<ObjectInfoBits>(attributes & GetBlockTypeBitMask)>(sizeCat)
        .GetAllocator()
        ->GetFreeObjectListOffset();
}

template <typename T>
void Recycler::AddSmallAllocator(SmallHeapBlockAllocator<T> *allocator, size_t sizeCat) {
    this->GetDefaultHeapInfo()->AddSmallAllocator(allocator, sizeCat);
}

template <typename T>
void Recycler::RemoveSmallAllocator(SmallHeapBlockAllocator<T> *allocator, size_t sizeCat) {
    this->GetDefaultHeapInfo()->RemoveSmallAllocator(allocator, sizeCat);
}

template <ObjectInfoBits attributes, typename T>
char *Recycler::SmallAllocatorAlloc(SmallHeapBlockAllocator<T> *allocator, size_t sizeCat, size_t size) {
    return this->GetDefaultHeapInfo()->SmallAllocatorAlloc<attributes>(this, allocator, sizeCat, size);
}

/*------------------------------------------------------------------------------------------------
 * Idle Decommit
 *------------------------------------------------------------------------------------------------*/

void Recycler::EnterIdleDecommit() {
    impl_->auto_heap_.EnterIdleDecommit();
    ::InterlockedCompareExchange(&needIdleDecommitSignal, IdleDecommitSignal_None, IdleDecommitSignal_NeedTimer);
}

void Recycler::LeaveIdleDecommit() {
    bool allowTimer = (this->concurrentIdleDecommitEvent != nullptr);
    IdleDecommitSignal idleDecommitSignal = impl_->auto_heap_.LeaveIdleDecommit(allowTimer);

    if (idleDecommitSignal != IdleDecommitSignal_None) {
        Assert(allowTimer);
        // Reduce the number of times we need to signal the background thread
        // by detecting whether the thread is waiting on a time out or not
        if (idleDecommitSignal == IdleDecommitSignal_NeedSignal ||
            ::InterlockedCompareExchange(&needIdleDecommitSignal, IdleDecommitSignal_NeedTimer,
                                         IdleDecommitSignal_None) == IdleDecommitSignal_NeedSignal) {
#if DBG
            if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::IdleDecommitPhase)) {
                Output::Print(u"Recycler Thread IdleDecommit Need Signal\n");
                Output::Flush();
            }
#endif

#pragma prefast(suppress : 6387,                                                                                       \
                "INVALID_PARAM_VALUE_1 We will never reach here if concurrentIdleDecommitEvent is NULL.");
            SetEvent(this->concurrentIdleDecommitEvent);
        }
    }
}

/*------------------------------------------------------------------------------------------------
 * Freeing
 *------------------------------------------------------------------------------------------------*/
bool Recycler::ExplicitFreeLeaf(void *buffer, size_t size) {
    return ExplicitFreeInternalWrapper<ObjectInfoBits::LeafBit>(buffer, size);
}

bool Recycler::ExplicitFreeNonLeaf(void *buffer, size_t size) {
    return ExplicitFreeInternalWrapper<ObjectInfoBits::NoBit>(buffer, size);
}

size_t Recycler::GetAllocSize(size_t size) {
    size_t allocSize = size;
#ifdef RECYCLER_MEMORY_VERIFY
    if (this->VerifyEnabled()) {
        allocSize += verifyPad + sizeof(size_t);
        Assert(allocSize > size);
    }
#endif

    return allocSize;
}

template <typename TBlockAttributes>
void Recycler::SetExplicitFreeBitOnSmallBlock(HeapBlock *heapBlock, size_t sizeCat, void *buffer,
                                              ObjectInfoBits attributes) {
    Assert(!heapBlock->IsLargeHeapBlock());
    Assert(heapBlock->GetObjectSize(buffer) == sizeCat);
    [[maybe_unused]] SmallHeapBlockT<TBlockAttributes> *smallBlock =
        static_cast<SmallHeapBlockT<TBlockAttributes> *>(heapBlock);
    if ((attributes & ObjectInfoBits::LeafBit) == LeafBit) {
        Assert(smallBlock->IsLeafBlock());
    } else {
        Assert(smallBlock->IsAnyNormalBlock());
    }

#ifdef RECYCLER_MEMORY_VERIFY
    smallBlock->SetExplicitFreeBitForObject(buffer);
#endif
}

template <ObjectInfoBits attributes>
bool Recycler::ExplicitFreeInternalWrapper(void *buffer, size_t size) {
    Assert(buffer != nullptr);
    Assert(size > 0);

    if (CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ExplicitFreePhase)) {
        return false;
    }

    size_t allocSize = GetAllocSize(size);

    if (HeapInfo::IsSmallObject(allocSize)) {
        return ExplicitFreeInternal<attributes, SmallAllocationBlockAttributes>(
            buffer, size, HeapInfo::GetAlignedSizeNoCheck(allocSize));
    }

    if (HeapInfo::IsMediumObject(allocSize)) {
        return ExplicitFreeInternal<attributes, MediumAllocationBlockAttributes>(
            buffer, size, HeapInfo::GetMediumObjectAlignedSizeNoCheck(allocSize));
    }

    return false;
}

template <ObjectInfoBits attributes, typename TBlockAttributes>
bool Recycler::ExplicitFreeInternal(void *buffer, size_t size, size_t sizeCat) {
    // If the GC is in sweep state while FreeInternal is called, we might be executing a finalizer
    // which called Free, which would cause a "sweepable" buffer to be free-listed. Don't allow this.
    // Also don't allow freeing while we're shutting down the recycler since finalizers get executed
    // at this stage too
    if (this->IsSweeping() || this->IsExiting()) {
        return false;
    }

    // We shouldn't be freeing object when we are running GC in thread
    Assert(this->IsConcurrentState() || !this->CollectionInProgress() || this->IsAllocatableCallbackState());

    DebugOnly(RecyclerHeapObjectInfo info);
    Assert(this->FindHeapObject(buffer, FindHeapObjectFlags_NoFreeBitVerify, info));
    Assert((info.GetAttributes() & ~ObjectInfoBits::LeafBit) == 0); // Only NoBit or LeafBit

    HeapInfo *heapInfo = this->GetHeapInfo();

    HeapBlock *heapBlock = this->FindHeapBlock(buffer);

    Assert(heapBlock != nullptr);

#if DBG
    Assert(heapInfo == heapBlock->GetHeapInfo());
#endif

    if (this->IsPageHeapEnabled()) {
#ifdef STACK_BACK_TRACE
        if (this->ShouldCapturePageHeapFreeStack()) {
            if (heapBlock->IsLargeHeapBlock()) {
                LargeHeapBlock *largeHeapBlock = static_cast<LargeHeapBlock *>(heapBlock);
                if (largeHeapBlock->InPageHeapMode()) {
                    largeHeapBlock->CapturePageHeapFreeStack();
                }
            }
        }
#endif

        // Don't do actual explicit free in page heap mode
        return false;
    }

    SetExplicitFreeBitOnSmallBlock<TBlockAttributes>(heapBlock, sizeCat, buffer, attributes);

    if (TBlockAttributes::IsMediumBlock) {
        heapInfo->FreeMediumObject<attributes>(buffer, sizeCat);
    } else {
        heapInfo->FreeSmallObject<attributes>(buffer, sizeCat);
    }

    if (size > sizeof(FreeObject) || TBlockAttributes::IsMediumBlock) {
        // Do this on the background somehow?
        byte expectedFill = 0;
        size_t fillSize = size - sizeof(FreeObject);

#ifdef RECYCLER_MEMORY_VERIFY
        if (this->VerifyEnabled()) {
            expectedFill = Recycler::VerifyMemFill;
        }
#endif

        memset(static_cast<char *>(buffer) + sizeof(FreeObject), expectedFill, fillSize);
    }

    return true;
}

/*------------------------------------------------------------------------------------------------
 * Allocation
 *------------------------------------------------------------------------------------------------*/

char *Recycler::TryLargeAlloc(HeapInfo *heap, size_t size, ObjectInfoBits attributes, bool nothrow) {
    Assert((attributes & InternalObjectInfoBitMask) == attributes);
    Assert(size != 0);

    size_t sizeCat = HeapInfo::GetAlignedSizeNoCheck(size);
    if (sizeCat == 0) {
        // overflow scenario
        // if onthrow is false, throw out of memory
        // otherwise, return null
        if (nothrow == false) {
            this->OutOfMemory();
        }
        return nullptr;
    }

    char *memBlock;
    if (heap->largeObjectBucket.largeBlockList != nullptr) {
        memBlock = heap->largeObjectBucket.largeBlockList->Alloc(sizeCat, attributes);
        if (memBlock != nullptr) {
#ifdef RECYCLER_ZERO_MEM_CHECK
            VerifyLargeAllocZeroFill(memBlock, sizeCat, attributes);
#endif
            return memBlock;
        }
    }

    // We don't care whether a GC happened here or not, because we are not reusing freed
    // large objects. We might try to allocate from existing block if we implement
    // large object reuse.
    if (!this->disableCollectOnAllocationHeuristics) {
        CollectNow<CollectOnAllocation>();
    }

    if (IsPageHeapEnabled()) {
        if (heap->largeObjectBucket.IsPageHeapEnabled(attributes)) {
            memBlock =
                heap->largeObjectBucket.PageHeapAlloc(this, sizeCat, size, attributes, heap->pageHeapMode, nothrow);
            if (memBlock != nullptr) {
#ifdef RECYCLER_ZERO_MEM_CHECK
                VerifyLargeAllocZeroFill(memBlock, size, attributes);
#endif
                return memBlock;
            }
        }
    }

    LargeHeapBlock *heapBlock = heap->AddLargeHeapBlock(sizeCat);
    if (heapBlock == nullptr) {
        return nullptr;
    }
    memBlock = heapBlock->Alloc(sizeCat, attributes);
    Assert(memBlock != nullptr);
#ifdef RECYCLER_ZERO_MEM_CHECK
    VerifyLargeAllocZeroFill(memBlock, sizeCat, attributes);
#endif
    return memBlock;
}

template <bool nothrow>
char *Recycler::LargeAlloc(HeapInfo *heap, size_t size, ObjectInfoBits attributes) {
    Assert((attributes & InternalObjectInfoBitMask) == attributes);

    size_t limit = MaxSingleAllocSizeInMB * 1024 * 1024;

    if (size >= limit) {
        if (nothrow == false) {
            if (GetRecyclerFlagsTable().EnableFatalErrorOnOOM) {
                if (this->IsMemProtectMode()) {
                    MemGCSingleAllocationLimit_unrecoverable_error();
                } else {
                    RecyclerSingleAllocationLimit_unrecoverable_error();
                }
            }
            this->OutOfMemory();
        } else {
            return nullptr;
        }
    }

    char *addr = TryLargeAlloc(heap, size, attributes, nothrow);
    if (addr == nullptr) {
        // Force a collection and try to allocate again.
        this->CollectNow<CollectNowForceInThread>();
        addr = TryLargeAlloc(heap, size, attributes, nothrow);
        if (addr == nullptr) {
            if (nothrow == false) {
                // Still fails, we are out of memory
                // Since nothrow is false, it's okay to throw here
                this->OutOfMemory();
            } else {
                return nullptr;
            }
        }
    }
    impl_->auto_heap_.uncollectedAllocBytes += size;
    return addr;
}

// Explicitly instantiate both versions of LargeAlloc
template char *Recycler::LargeAlloc<true>(HeapInfo *heap, size_t size, ObjectInfoBits attributes);
template char *Recycler::LargeAlloc<false>(HeapInfo *heap, size_t size, ObjectInfoBits attributes);

void Recycler::OutOfMemory() { outOfMemoryFunc(); }

void Recycler::GetNormalHeapBlockAllocatorInfoForNativeAllocation(void *recyclerAddr, size_t allocSize,
                                                                  void *&allocatorAddress, uint32_t &endAddressOffset,
                                                                  uint32_t &freeListOffset, bool allowBumpAllocation) {
    Assert(recyclerAddr);
    return static_cast<Recycler *>(recyclerAddr)
        ->GetNormalHeapBlockAllocatorInfoForNativeAllocation(allocSize, allocatorAddress, endAddressOffset,
                                                             freeListOffset, allowBumpAllocation);
}

void Recycler::GetNormalHeapBlockAllocatorInfoForNativeAllocation(size_t allocSize, void *&allocatorAddress,
                                                                  uint32_t &endAddressOffset, uint32_t &freeListOffset,
                                                                  bool allowBumpAllocation) {
    Assert(HeapInfo::IsAlignedSize(allocSize));
    Assert(HeapInfo::IsSmallObject(allocSize));

    allocatorAddress = reinterpret_cast<std::byte *>(&impl_->auto_heap_.defaultHeap.heapBuckets) +
        sizeof(HeapBucketGroup<SmallAllocationBlockAttributes>) *
            (static_cast<uint>(allocSize >> HeapConstants::ObjectAllocationShift) - 1) +
        HeapBucketGroup<SmallAllocationBlockAttributes>::GetHeapBucketOffset() +
        HeapBucketT<SmallNormalHeapBlockT<SmallAllocationBlockAttributes>>::GetAllocatorHeadOffset();

    endAddressOffset =
        SmallHeapBlockAllocator<SmallNormalHeapBlockT<SmallAllocationBlockAttributes>>::GetEndAddressOffset();
    freeListOffset =
        SmallHeapBlockAllocator<SmallNormalHeapBlockT<SmallAllocationBlockAttributes>>::GetFreeObjectListOffset();

    Assert(allocatorAddress == GetAddressOfAllocator<NoBit>(allocSize));
    Assert(endAddressOffset == GetEndAddressOffset<NoBit>(allocSize));
    Assert(freeListOffset == GetFreeObjectListOffset<NoBit>(allocSize));
    Assert(allowBumpAllocation == AllowNativeCodeBumpAllocation());

    if (!allowBumpAllocation) {
        freeListOffset = endAddressOffset;
    }
}

bool Recycler::AllowNativeCodeBumpAllocation() {
#ifdef RECYCLER_MEMORY_VERIFY
    if (this->verifyEnabled) {
        return false;
    }
#endif

    // Don't allow bump allocation in the JIT when page heap is turned on
    if (this->IsPageHeapEnabled()) {
        return false;
    }

    return true;
}

void Recycler::TrackNativeAllocatedMemoryBlock(Recycler *recycler, void *memBlock, size_t sizeCat) {
    Assert(HeapInfo::IsAlignedSize(sizeCat));
    Assert(HeapInfo::IsSmallObject(sizeCat));
#ifdef RECYCLER_MEMORY_VERIFY
    AssertMsg(!recycler->VerifyEnabled(),
              "Why did we register allocation tracking callback if all allocations are forced to slow path?");
#endif
}

/*------------------------------------------------------------------------------------------------
 * FindRoots
 *------------------------------------------------------------------------------------------------*/

static void *GetStackBase() {
    size_t highLimit = 0;
    size_t lowLimit = 0;
    ::GetCurrentThreadStackLimits(&lowLimit, &highLimit);
    return reinterpret_cast<void *>(highLimit);
}

#if _M_ARM64
#define SAVE_THREAD_CONTEXT()                                                                                          \
    arm64_SAVE_REGISTERS(impl_->saved_thread_context_.GetRegisters());                                                 \
    SAVE_THREAD_ASAN_FAKE_STACK()
#elif _M_AMD64
#define SAVE_THREAD_CONTEXT()                                                                                          \
    amd64_SAVE_REGISTERS(impl_->saved_thread_context_.GetRegisters());                                                 \
    SAVE_THREAD_ASAN_FAKE_STACK()
#else
#error Unexpected architecture
#endif

size_t Recycler::ScanArena(ArenaData *alloc, bool background) {
#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::FindRootPhase)) {
        this->forceTraceMark = true;
        Output::Print(u"Scanning Guest Arena %p: ", alloc);
    }
#endif

    size_t scanRootBytes = 0;
    BEGIN_DUMP_OBJECT_ADDRESS(u"Guest Arena", alloc);

    // The new write watch batching logic broke the write watch handling here.
    // For now, just disable write watch for guest arenas.
    // TODO: Re-enable this in the future.
#if FALSE
    // Note, guest arenas are allocated out of the large block page allocator.
    bool writeWatch = alloc->GetPageAllocator() == &this->recyclerLargeBlockPageAllocator;

    // Only use write watch when we are doing rescan (Partial collect or finish concurrent)
    if (writeWatch && this->collectionState == CollectionStateRescanFindRoots) {
        scanRootBytes += TryMarkBigBlockListWithWriteWatch(alloc->GetBigBlocks(background));
        scanRootBytes += TryMarkBigBlockListWithWriteWatch(alloc->GetFullBlocks());
    } else
#endif
    {
        scanRootBytes += TryMarkBigBlockList(alloc->GetBigBlocks(background));
        scanRootBytes += TryMarkBigBlockList(alloc->GetFullBlocks());
    }
    scanRootBytes += TryMarkArenaMemoryBlockList(alloc->GetMemoryBlocks());
    END_DUMP_OBJECT(this);
#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::FindRootPhase)) {
        this->forceTraceMark = false;
        Output::Print(u"\n");
        Output::Flush();
    }
#endif

    // The arena has been scanned so the full blocks can be rearranged at this point
    alloc->SetLockBlockList(false);

    return scanRootBytes;
}

#if DBG
bool Recycler::ExpectStackSkip() const {
    // Okay to skip the stack scan if we're in leak check mode
    bool expectStackSkip = false;

#ifdef RECYCLER_DUMP_OBJECT_GRAPH
    expectStackSkip = expectStackSkip || (this->objectGraphDumper != nullptr);
#endif

    return expectStackSkip || isExternalStackSkippingGC;
}
#endif

#pragma warning(push)
#pragma warning(disable : 4731) // 'pointer' : frame pointer register 'register' modified by inline assembly code

size_t Recycler::ScanStack() {
    if (this->skipStack) {
        Assert(this->isFinishGCOnIdle || this->isConcurrentGCOnIdle || this->ExpectStackSkip());
        return 0;
    }

#ifdef RECYCLER_STATS
    size_t lastMarkCount = this->collectionStats.markData.markCount;
#endif

    SAVE_THREAD_CONTEXT();
    void *stackTop = impl_->saved_thread_context_.GetStackTop();

    void *stackStart = GetStackBase();
    Assert(stackStart > stackTop);
    size_t stackScanned = static_cast<size_t>(static_cast<char *>(stackStart) - static_cast<char *>(stackTop));

#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::ScanStackPhase)) {
        this->forceTraceMark = true;
        Output::Print(u"Scanning Stack %p(%8d): ", stackTop,
                      static_cast<char *>(stackStart) - static_cast<char *>(stackTop));
    }
#endif

    collectionWrapper->OnScanStackCallback(static_cast<void **>(stackTop), stackScanned,
                                           impl_->saved_thread_context_.GetRegisters(),
                                           sizeof(void *) * SavedRegisterState::NumRegistersToSave);

    bool doSpecialMark = collectionWrapper->DoSpecialMarkOnScanStack();

    BEGIN_DUMP_OBJECT(this, u"Registers");
    // We will not scan interior pointers on stack if we are not in script or we are in mem-protect mode.
    if (!this->HasNativeGCHost() && (!this->isInScript || this->IsMemProtectMode())) {
        if (doSpecialMark) {
            ScanMemoryInline<true>(impl_->saved_thread_context_.GetRegisters(),
                                   sizeof(void *) * SavedRegisterState::NumRegistersToSave);
        } else {
            ScanMemoryInline<false>(impl_->saved_thread_context_.GetRegisters(),
                                    sizeof(void *) * SavedRegisterState::NumRegistersToSave);
        }
    } else {
        // We may have interior pointers on the stack such as pointers in the middle of the character buffers backing a
        // JavascriptString or SubString object. To prevent UAFs of these buffers after the GC we will always do
        // MarkInterior for the pointers on stack. This is necessary only when we are doing a GC while running a script
        // or when we have a host who allocates objects on the Chakra heap.
        if (doSpecialMark) {
            ScanMemoryInline<true, true /* forceInterior */>(impl_->saved_thread_context_.GetRegisters(),
                                                             sizeof(void *) * SavedRegisterState::NumRegistersToSave);
        } else {
            ScanMemoryInline<false, true /* forceInterior */>(impl_->saved_thread_context_.GetRegisters(),
                                                              sizeof(void *) * SavedRegisterState::NumRegistersToSave);
        }
    }
    END_DUMP_OBJECT(this);

    BEGIN_DUMP_OBJECT(this, u"Stack");
    // We will not scan interior pointers on stack if we are not in script or we are in mem-protect mode.
    if (!this->HasNativeGCHost() && (!this->isInScript || this->IsMemProtectMode())) {
        if (doSpecialMark) {
            ScanMemoryInline<true>(static_cast<void **>(stackTop), stackScanned);
        } else {
            ScanMemoryInline<false>(static_cast<void **>(stackTop), stackScanned);
        }
    } else {
        // We may have interior pointers on the stack such as pointers in the middle of the character buffers backing a
        // JavascriptString or SubString object. To prevent UAFs of these buffers after the GC we will always do
        // MarkInterior for the pointers on stack. This is necessary only when we are doing a GC while running a script
        // or when we have a host who allocates objects on the Chakra heap.
        if (doSpecialMark) {
            ScanMemoryInline<true, true /* forceInterior */>(static_cast<void **>(stackTop), stackScanned);
        } else {
            ScanMemoryInline<false, true /* forceInterior */>(static_cast<void **>(stackTop), stackScanned);
        }
    }
    END_DUMP_OBJECT(this);

#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::ScanStackPhase)) {
        this->forceTraceMark = false;
        Output::Print(u"\n");
        Output::Flush();
    }
#endif

    RECYCLER_STATS_ADD(this, stackCount, this->collectionStats.markData.markCount - lastMarkCount);
    return stackScanned;
}

#pragma warning(pop)

template <bool background>
size_t Recycler::ScanPinnedObjects() {
    size_t scanRootBytes = 0;
    BEGIN_DUMP_OBJECT(this, u"Pinned");
    {
        this->TryMarkNonInterior(transientPinnedObject, &transientPinnedObject /* parentReference */);
        if (this->scanPinnedObjectMap) {
            // We are scanning the pinned object map now, we don't need to rescan unless
            // we reset mark or we add stuff to the map in Recycler::AddRef
            this->scanPinnedObjectMap = false;
            impl_->pinned_object_map_.MapAndRemoveIf([this, &scanRootBytes](void *obj, PinRecord const &refCount) {
                if (refCount == 0) {
                    // Only remove if we are not doing this in the background.
                    return !background;
                }
                this->TryMarkNonInterior(obj,
                                         static_cast<void *>(const_cast<PinRecord *>(&refCount)) /* parentReference */);
                scanRootBytes += sizeof(void *);
                return false;
            });

            if (!background) {
                this->hasPendingUnpinnedObject = false;
            }
        }
    }

    END_DUMP_OBJECT(this);

    if (background) {
        // Re-enable resize now that we are done
        impl_->pinned_object_map_.EnableResize();
    }
    return scanRootBytes;
}

class RecyclerScanMemoryCallback {
public:
    RecyclerScanMemoryCallback(Recycler *recycler) : recycler(recycler) {}

    void operator()(void **obj, size_t byteCount) { this->recycler->ScanMemoryInline<false>(obj, byteCount); }

private:
    Recycler *recycler;
};

size_t Recycler::FindRoots() {
    size_t scanRootBytes = 0;
#ifdef RECYCLER_STATS
    size_t lastMarkCount = this->collectionStats.markData.markCount;
#endif

#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::FindRootPhase)) {
        this->forceTraceMark = true;
        Output::Print(u"Scanning Pinned Objects: ");
    }
#endif

    scanRootBytes += this->ScanPinnedObjects</*background = */ false>();

#if DBG_DUMP
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::MarkPhase) ||
        GetRecyclerFlagsTable().Trace.IsEnabled(Js::FindRootPhase)) {
        this->forceTraceMark = false;
        Output::Print(u"\n");
        Output::Flush();
    }
#endif

    Assert(!this->hasPendingConcurrentFindRoot);
    DListBase<GuestArenaAllocator>::EditingIterator guestArenaIter(&impl_->guest_arena_list_);
    while (guestArenaIter.Next()) {
        GuestArenaAllocator &allocator = guestArenaIter.Data();
        if (allocator.pendingDelete) {
            Assert(this->hasPendingDeleteGuestArena);
            allocator.SetLockBlockList(false);

            guestArenaIter.RemoveCurrent(&HeapAllocator::Instance);
        } else if (this->backgroundFinishMarkCount == 0) {
            // Only scan arena if we haven't finished mark in the background
            // (which is true if concurrent GC is disabled)
            scanRootBytes += ScanArena(&allocator, false);
        }
    }
    this->hasPendingDeleteGuestArena = false;

    DList<ArenaData *, HeapAllocator>::Iterator externalGuestArenaIter(&impl_->external_guest_arena_list_);
    while (externalGuestArenaIter.Next()) {
        scanRootBytes += ScanArena(externalGuestArenaIter.Data(), false);
    }

    this->ScanImplicitRoots();

    RECYCLER_STATS_ADD(this, rootCount, this->collectionStats.markData.markCount - lastMarkCount);
    return scanRootBytes;
}

void Recycler::ScanImplicitRoots() {
    if (this->enableScanImplicitRoots) {
        if (!this->hasScannedInitialImplicitRoots) {
            this->ScanInitialImplicitRoots();
            this->hasScannedInitialImplicitRoots = true;
        } else {
            this->ScanNewImplicitRoots();
        }
    }
}

size_t Recycler::TryMarkArenaMemoryBlockList(ArenaMemoryBlock *memoryBlocks) {
    size_t scanRootBytes = 0;
    ArenaMemoryBlock *blockp = memoryBlocks;
    while (blockp != NULL) {
        void **base = reinterpret_cast<void **>(blockp->GetBytes());
        size_t byteCount = blockp->nbytes;
        scanRootBytes += byteCount;
        this->ScanMemory<false>(base, byteCount);
        blockp = blockp->next;
    }
    return scanRootBytes;
}

#if FALSE
size_t Recycler::TryMarkBigBlockListWithWriteWatch(BigBlock *memoryBlocks) {
    uint32_t pageSize = AutoSystemInfo::PageSize;
    size_t scanRootBytes = 0;
    BigBlock *blockp = memoryBlocks;

    // Reset the write watch bit if we are scanning this in the background thread
    uint32_t const writeWatchFlags = this->IsConcurrentFindRootState() ? WRITE_WATCH_FLAG_RESET : 0;
    while (blockp != NULL) {
        char *currentAddress = (char *)blockp->GetBytes();
        char *endAddress = currentAddress + blockp->currentByte;
        char *currentPageStart = (char *)blockp->allocation;
        while (currentAddress < endAddress) {
            void *written;
            size_t count = 1;
            if (::GetWriteWatch(writeWatchFlags, currentPageStart, AutoSystemInfo::PageSize, &written, &count,
                                &pageSize) != 0 ||
                count == 1) {
                char *currentEnd = std::min(currentPageStart + pageSize, endAddress);
                size_t byteCount = (size_t)(currentEnd - currentAddress);
                scanRootBytes += byteCount;
                this->ScanMemory<false>((void **)currentAddress, byteCount);
            }

            currentPageStart += pageSize;
            currentAddress = currentPageStart;
        }
        blockp = blockp->nextBigBlock;
    }
    return scanRootBytes;
}
#endif

size_t Recycler::TryMarkBigBlockList(BigBlock *memoryBlocks) {
    size_t scanRootBytes = 0;
    BigBlock *blockp = memoryBlocks;
    while (blockp != NULL) {
        void **base = reinterpret_cast<void **>(blockp->GetBytes());
        size_t byteCount = blockp->currentByte;
        scanRootBytes += byteCount;
        this->ScanMemory<false>(base, byteCount);
        blockp = blockp->nextBigBlock;
    }
    return scanRootBytes;
}

void Recycler::ScanInitialImplicitRoots() { impl_->auto_heap_.ScanInitialImplicitRoots(); }

void Recycler::ScanNewImplicitRoots() { impl_->auto_heap_.ScanNewImplicitRoots(); }

/*------------------------------------------------------------------------------------------------
 * Mark
 *------------------------------------------------------------------------------------------------*/
void Recycler::ResetMarks(ResetMarkFlags flags) {
    Assert(!this->CollectionInProgress());
    this->SetCollectionState(CollectionStateResetMarks);

    Assert(IsMarkStackEmpty());
    this->scanPinnedObjectMap = true;
    this->hasScannedInitialImplicitRoots = false;

    impl_->heap_block_map_.ResetMarks();

    impl_->auto_heap_.ResetMarks(flags);
}

#if DBG
void Recycler::CheckAllocExternalMark() const {
    Assert(!disableThreadAccessCheck);
    Assert(GetCurrentThreadContextId() == mainThreadId);
    Assert(this->IsMarkState() && collectionState != CollectionStateConcurrentMark);
}
#endif

void Recycler::TryExternalMarkNonInterior(void *candidate) {
    Assert(!this->IsConcurrentExecutingState());
    this->TryMarkNonInterior(candidate);
}

void Recycler::TryMarkNonInterior(void *candidate, void *parentReference) {
    Assert(!isHeapEnumInProgress);
    Assert(this->collectionState != CollectionStateParallelMark);
    impl_->mark_context_.Mark</*parallel */ false, /* interior */ false, /* doSpecialMark */ false>(candidate,
                                                                                                    parentReference);
}

void Recycler::TryMarkInterior(void *candidate, void *parentReference) {
    Assert(!isHeapEnumInProgress);
    Assert(this->collectionState != CollectionStateParallelMark);
    impl_->mark_context_.Mark</*parallel */ false, /* interior */ true, /* doSpecialMark */ false>(candidate,
                                                                                                   parentReference);
}

template <bool parallel, bool interior>
void Recycler::ProcessMarkContext(MarkContext *markContext) {
    // Copying the markContext onto the stack messes up tracked object handling, because
    // the tracked object will call TryMark[Non]Interior to report its references.
    // These functions implicitly use the main markContext on the Recycler, but this will
    // be overridden if we're processing the main markContext here.
    // So, don't do this if we are going to process tracked objects.
    // (This will be the case if we're not queuing and we're not in partial mode, which ignores tracked objects.)
    // In this case we shouldn't be parallel anyway, so we don't need to worry about cache behavior.
    // We should revisit how we manage markContexts in general in the future, and clean this up
    // by passing the MarkContext through to the tracked object's Mark method.
    if (this->inPartialCollectMode || DoQueueTrackedObject()) {
        // The markContext as passed is one of the markContexts that lives on the Recycler.
        // Copy it locally for processing.
        // This serves two purposes:
        // (1) Allow for better codegen because the markContext is local and we don't need to track the this pointer
        // separately
        //      (because all the key processing is inlined into this function).
        // (2) Ensure we don't have weird cache behavior because we're accidentally writing to the same cache line from
        //      multiple threads during parallel marking.

        MarkContext localMarkContext = *markContext;

        // Do the actual marking.
        localMarkContext.ProcessMark<parallel, interior>();

        // Copy back to the original location.
        *markContext = localMarkContext;

        // Clear the local mark context.
        localMarkContext.Clear();
    } else {
        Assert(!parallel);
        markContext->ProcessMark<parallel, interior>();
    }
}

void Recycler::ProcessMark(bool background) {

    if (this->enableScanInteriorPointers) {
        this->ProcessMarkContext</* parallel */ false, /* interior */ true>(&impl_->mark_context_);
    } else {
        this->ProcessMarkContext</* parallel */ false, /* interior */ false>(&impl_->mark_context_);
    }

    DebugOnly(impl_->mark_context_.VerifyPostMarkState());
}

void Recycler::ProcessParallelMark(bool background, MarkContext *markContext) {

    if (this->enableScanInteriorPointers) {
        this->ProcessMarkContext</* parallel */ true, /* interior */ true>(markContext);
    } else {
        this->ProcessMarkContext</* parallel */ true, /* interior */ false>(markContext);
    }
}

void Recycler::Mark() {
    // Marking in thread, we can just pre-mark them
    ResetMarks(this->enableScanImplicitRoots ? ResetMarkFlags_InThreadImplicitRoots : ResetMarkFlags_InThread);
    this->SetCollectionState(CollectionStateFindRoots);
    RootMark(CollectionStateMark);
}

void Recycler::StartQueueTrackedObject() {
    Assert(!this->queueTrackedObject);
    Assert(!this->HasPendingTrackObjects());
    Assert(this->clientTrackedObjectList.Empty());
    Assert(!this->inPartialCollectMode);
    this->queueTrackedObject = true;
}

bool Recycler::DoQueueTrackedObject() const {
    Assert(this->queueTrackedObject || !this->IsConcurrentMarkState());
    Assert(this->queueTrackedObject || this->isProcessingTrackedObjects || !this->HasPendingTrackObjects());
    Assert(this->queueTrackedObject || this->inPartialCollectMode ||
           !(this->collectionState == CollectionStateParallelMark));
    Assert(!this->queueTrackedObject || (this->clientTrackedObjectList.Empty() && !this->inPartialCollectMode));
    return this->queueTrackedObject;
}

void Recycler::ResetCollectionState() {
    Assert(IsMarkStackEmpty());

    this->SetCollectionState(CollectionStateNotCollecting);
    this->backgroundFinishMarkCount = 0;
    this->inExhaustiveCollection = false;
    this->inDecommitNowCollection = false;

    CleanupPendingUnroot();

    if (inPartialCollectMode) {
        FinishPartialCollect();
    }
    Assert(!this->DoQueueTrackedObject());
#ifdef RECYCLER_FINALIZE_CHECK
    // Reset the collection stats.
    this->collectionStats.finalizeCount = this->impl_->auto_heap_.GetFinalizeCount();
#endif
}

void Recycler::ResetMarkCollectionState() {
    // If we aborted after doing a background Rescan, there will be entries in the markContext.
    // Abort these entries and reset the markContext state.
    impl_->mark_context_.Abort();

    // If we aborted after doing a background parallel Mark, we wouldn't have cleaned up the
    // parallel markContexts yet. Clean these up now.
    // Note parallelMarkContext1 is not used in background parallel (see DoBackgroundParallelMark)
    impl_->parallel_mark_context2_.Cleanup();
    impl_->parallel_mark_context3_.Cleanup();

    this->ClearNeedOOMRescan();
    DebugOnly(this->isProcessingRescan = false);

    // If we're reseting the mark collection state, we need to unlock the block list
    DListBase<GuestArenaAllocator>::EditingIterator guestArenaIter(&impl_->guest_arena_list_);
    while (guestArenaIter.Next()) {
        GuestArenaAllocator &allocator = guestArenaIter.Data();
        allocator.SetLockBlockList(false);
    }

    this->queueTrackedObject = false;
    ResetCollectionState();
}

void Recycler::ResetHeuristicCounters() {
    impl_->auto_heap_.lastUncollectedAllocBytes = impl_->auto_heap_.uncollectedAllocBytes;
    impl_->auto_heap_.uncollectedAllocBytes = 0;
    impl_->auto_heap_.uncollectedExternalBytes = 0;
    ResetPartialHeuristicCounters();
}

void Recycler::ResetPartialHeuristicCounters() { impl_->auto_heap_.uncollectedNewPageCount = 0; }

void Recycler::ScheduleNextCollection() {
    this->tickCountNextCollection = ::GetTickCount() + RecyclerHeuristic::TickCountCollection;
    this->tickCountNextFinishCollection = ::GetTickCount() + RecyclerHeuristic::TickCountFinishCollection;
}

void Recycler::PrepareSweep() { impl_->auto_heap_.PrepareSweep(); }

size_t Recycler::RescanMark(uint32_t waitTime) {
    bool const onLowMemory = this->NeedOOMRescan();

    // REVIEW: Why are we asserting for DoQueueTrackedObject here?
    // Should we split this into different asserts depending on whether
    // concurrent or partial is enabled?
    Assert(this->inPartialCollectMode || DoQueueTrackedObject());

    {
        // We are about to do a rescan mark, which for consistency requires the runtime to stop any additional mutator
        // threads
        AUTO_NO_EXCEPTION_REGION;
        collectionWrapper->PreRescanMarkCallback();
    }

    // Always called in-thread
    Assert(collectionState == CollectionStateRescanFindRoots);
    if (!onLowMemory && // Don't do background finish mark if we are low on memory
                        // Only do background finish mark if we have a time limit or it is forced
        (CUSTOM_PHASE_FORCE1(GetRecyclerFlagsTable(), Js::BackgroundFinishMarkPhase) || waitTime != INFINITE) &&
        // Don't do background finish mark if we failed to finish mark too many times
        (this->backgroundFinishMarkCount < RecyclerHeuristic::MaxBackgroundFinishMarkCount())) {
        this->PrepareBackgroundFindRoots();
        if (StartConcurrent(CollectionStateConcurrentFinishMark)) {
            this->backgroundFinishMarkCount++;
            this->PrepareSweep();
            const BOOL waited = WaitForConcurrentThread(waitTime, RecyclerWaitReason::RescanMark);
            if (!waited) {
                CUSTOM_PHASE_PRINT_TRACE1(GetRecyclerFlagsTable(), Js::BackgroundFinishMarkPhase,
                                          u"Finish mark timed out\n");

                {
                    // We timed out doing the finish mark, notify the runtime
                    AUTO_NO_EXCEPTION_REGION;
                    collectionWrapper->RescanMarkTimeoutCallback();
                }

                return Recycler::InvalidScanRootBytes;
            }
            Assert(collectionState == CollectionStateRescanWait);
            this->SetCollectionState(CollectionStateRescanFindRoots);
            return this->backgroundRescanRootBytes;
        }
        this->RevertPrepareBackgroundFindRoots();
    }
    this->backgroundFinishMarkCount = 0;
    return FinishMarkRescan(false) * AutoSystemInfo::PageSize;
}

size_t Recycler::FinishMark(uint32_t waitTime) {
    size_t scannedRootBytes = RescanMark(waitTime);
    Assert(waitTime != INFINITE || scannedRootBytes != Recycler::InvalidScanRootBytes);
    if (scannedRootBytes != Recycler::InvalidScanRootBytes) {
        if (this->inPartialCollectMode) {
            ProcessClientTrackedObjects();
        } else if (DoQueueTrackedObject()) {

            ProcessTrackedObjects();
        }

        // Continue to mark from root one more time
        scannedRootBytes += RootMark(CollectionStateRescanMark);
    }
    return scannedRootBytes;
}

void Recycler::DoParallelMark() {
    Assert(this->enableParallelMark);
    Assert(this->maxParallelism > 1 && this->maxParallelism <= 4);

    // Split the mark stack into [this->maxParallelism] equal pieces.
    // The actual # of splits is returned, in case the stack was too small to split that many ways.
    MarkContext *splitContexts[3] = {&impl_->parallel_mark_context1_, &impl_->parallel_mark_context2_,
                                     &impl_->parallel_mark_context3_};
    uint actualSplitCount = impl_->mark_context_.Split(this->maxParallelism - 1, splitContexts);

    Assert(actualSplitCount <= 3);

    // If we failed to split at all, just mark in thread with no parallelism.
    if (actualSplitCount == 0) {
        this->ProcessMark(false);

        return;
    }

    // We need to queue tracked objects while we mark in parallel.
    // (Unless it's a partial collect, in which case we don't process tracked objects at all)
    if (!this->inPartialCollectMode) {
        StartQueueTrackedObject();
    }

    // Kick off marking on the background thread
    bool concurrentSuccess = StartConcurrent(CollectionStateParallelMark);

    // If there's enough work to split, then kick off marking on parallel threads too.
    // If the threads haven't been created yet, this will create them (or fail).
    bool parallelSuccess1 = false;
    bool parallelSuccess2 = false;
    if (concurrentSuccess && actualSplitCount >= 2) {
        parallelSuccess1 = parallelThread1.StartConcurrent();
        if (parallelSuccess1 && actualSplitCount == 3) {
            parallelSuccess2 = parallelThread2.StartConcurrent();
        }
    }

    // Process our portion of the split.
    this->ProcessParallelMark(false, &impl_->parallel_mark_context1_);

    // If we successfully launched parallel work, wait for it to complete.
    // If we failed, then process the work in-thread now.
    if (concurrentSuccess) {
        WaitForConcurrentThread(INFINITE, RecyclerWaitReason::DoParallelMark);
    } else {
        this->ProcessParallelMark(false, &impl_->mark_context_);
    }

    if (actualSplitCount >= 2) {
        if (parallelSuccess1) {
            parallelThread1.WaitForConcurrent();
        } else {
            this->ProcessParallelMark(false, &impl_->parallel_mark_context2_);
        }

        if (actualSplitCount == 3) {
            if (parallelSuccess2) {
                parallelThread2.WaitForConcurrent();
            } else {
                this->ProcessParallelMark(false, &impl_->parallel_mark_context3_);
            }
        }
    }

    this->SetCollectionState(CollectionStateMark);

    // Process tracked objects, if any, then do one final mark phase in case they marked any new objects.
    // (Unless it's a partial collect, in which case we don't process tracked objects at all)
    if (!this->inPartialCollectMode) {
        this->ProcessTrackedObjects();
        this->ProcessMark(false);
    } else {
        Assert(!this->HasPendingTrackObjects());
    }
}

void Recycler::DoBackgroundParallelMark() {
    // Split the mark stack into [this->maxParallelism - 1] equal pieces (thus, "- 2" below).
    // The actual # of splits is returned, in case the stack was too small to split that many ways.
    // The parallel threads are hardwired to use parallelMarkContext2/3, so we split using those.
    uint actualSplitCount = 0;
    MarkContext *splitContexts[2] = {&impl_->parallel_mark_context2_, &impl_->parallel_mark_context3_};
    if (this->enableParallelMark) {
        Assert(this->maxParallelism > 1 && this->maxParallelism <= 4);
        if (this->maxParallelism > 2) {
            actualSplitCount = impl_->mark_context_.Split(this->maxParallelism - 2, splitContexts);
        }
    }

    Assert(actualSplitCount <= 2);

    // If we failed to split at all, just mark in thread with no parallelism.
    if (actualSplitCount == 0) {
        this->ProcessMark(true);
        return;
    }

    // We should already be set up to queue tracked objects, unless this is a partial collect
    Assert(this->DoQueueTrackedObject() || this->inPartialCollectMode);

    this->SetCollectionState(CollectionStateBackgroundParallelMark);

    // Kick off marking on parallel threads too, if there is work for them
    // If the threads haven't been created yet, this will create them (or fail).
    bool parallelSuccess1 = false;
    bool parallelSuccess2 = false;
    parallelSuccess1 = parallelThread1.StartConcurrent();
    if (parallelSuccess1 && actualSplitCount == 2) {
        parallelSuccess2 = parallelThread2.StartConcurrent();
    }

    // Process our portion of the split.
    this->ProcessParallelMark(true, &impl_->mark_context_);

    // If we successfully launched parallel work, wait for it to complete.
    // If we failed, then process the work in-thread now.
    if (parallelSuccess1) {
        parallelThread1.WaitForConcurrent();
    } else {
        this->ProcessParallelMark(true, &impl_->parallel_mark_context2_);
    }

    if (actualSplitCount == 2) {
        if (parallelSuccess2) {
            parallelThread2.WaitForConcurrent();
        } else {
            this->ProcessParallelMark(true, &impl_->parallel_mark_context3_);
        }
    }

    this->SetCollectionState(CollectionStateConcurrentMark);
}

size_t Recycler::RootMark(CollectionState markState) {
    size_t scannedRootBytes = 0;
    Assert(!this->NeedOOMRescan() || markState == CollectionStateRescanMark);

    Assert(collectionState ==
           (markState == CollectionStateMark ? CollectionStateFindRoots : CollectionStateRescanFindRoots));

    BOOL stacksScannedByRuntime = FALSE;
    {
        // We are about to scan roots in thread, notify the runtime first so it can stop threads if necessary and also
        // provide additional roots
        AUTO_NO_EXCEPTION_REGION;
        RecyclerScanMemoryCallback scanMemory(this);
        scannedRootBytes += collectionWrapper->RootMarkCallback(scanMemory, &stacksScannedByRuntime);
    }

    scannedRootBytes += FindRoots();

    if (!stacksScannedByRuntime) {
        // The runtime did not scan the stack(s) for us, so we use the normal Recycler code.
        scannedRootBytes += ScanStack();
    }

    this->SetCollectionState(markState);

    if (this->enableParallelMark) {
        this->DoParallelMark();
    } else {
        this->ProcessMark(false);
    }

    if (this->EndMark()) {
        // REVIEW: This heuristic doesn't apply when partial is off so there's no need
        // to modify scannedRootBytes here, correct?
        // return large root scanned byte to not get into partial mode if we are low on memory
        scannedRootBytes = RecyclerSweepManager::MaxPartialCollectRescanRootBytes + 1;
    }

    return scannedRootBytes;
}

bool Recycler::EndMarkCheckOOMRescan() {
    bool oomRescan = false;
    if (this->NeedOOMRescan()) {
#ifdef RECYCLER_DUMP_OBJECT_GRAPH
        if (this->objectGraphDumper) {
            // Do not complete the mark if we are just dumping the object graph
            // Just report out of memory
            this->objectGraphDumper->isOutOfMemory = true;
            this->ClearNeedOOMRescan();
        } else
#endif
        {
            EndMarkOnLowMemory();
            oomRescan = true;
        }
    }

    // Done with the mark stack, it should be empty.
    // Release pages it is holding.
    Assert(!HasPendingMarkObjects());
    Assert(!HasPendingTrackObjects());
    return oomRescan;
}

void Recycler::FinishWrapperObjectTracing() {
    // TODO:akatti:Add ETW event for this.
    //  Tracing would have generated more work for mark and marking might generate more work for tracing.
    //  We continue until we find no more pending tracing work.
    this->ProcessMark(false);

    this->ClearNeedExternalWrapperTracing();
}

bool Recycler::EndMark() {
    Assert(!this->DoQueueTrackedObject());
    Assert(this->clientTrackedObjectList.Empty());

    {
        // We have finished marking
        AUTO_NO_EXCEPTION_REGION;
        if (this->needExternalWrapperTracing) {
            this->FinishWrapperObjectTracing();
        }

        collectionWrapper->EndMarkCallback();
    }

    bool oomRescan = EndMarkCheckOOMRescan();

    if (ProcessObjectBeforeCollectCallbacks()) {
        // callbacks may trigger additional marking, need to check OOMRescan again
        oomRescan |= EndMarkCheckOOMRescan();
    }

    // Clean up mark contexts, which will release held free pages
    // Do this for all contexts before we decommit, to make sure all pages are freed
    impl_->mark_context_.Cleanup();
    impl_->parallel_mark_context1_.Cleanup();
    impl_->parallel_mark_context2_.Cleanup();
    impl_->parallel_mark_context3_.Cleanup();

    // Decommit all pages
    impl_->mark_context_.DecommitPages();
    impl_->parallel_mark_context1_.DecommitPages();
    impl_->parallel_mark_context2_.DecommitPages();
    impl_->parallel_mark_context3_.DecommitPages();

    return oomRescan;
}

void Recycler::EndMarkOnLowMemory() {
    Assert(this->NeedOOMRescan());
    this->inEndMarkOnLowMemory = true;

    // Treat this as a concurrent mark reset so that we don't invalidate the allocators

    // Try to release as much memory as possible
    impl_->auto_heap_.DecommitNow();

    uint iterations = 0;

    do {
        Assert(this->clientTrackedObjectList.Empty());

        // Always queue tracked objects during rescan, to avoid changes to mark state.
        // (Unless we're in a partial, in which case we ignore tracked objects)
        Assert(!this->DoQueueTrackedObject());
        if (!this->inPartialCollectMode) {
            this->StartQueueTrackedObject();
        }

        this->SetCollectionState(CollectionStateRescanFindRoots);

        this->ClearNeedOOMRescan();

#if DBG
        Assert(!this->isProcessingRescan);
        this->isProcessingRescan = true;
#endif

        if (!impl_->heap_block_map_.OOMRescan(this)) {
            // Kill the process- we couldn't even rescan a single block
            // We are in pretty low memory state at this point
            // The fail-fast is present for two reasons:
            // 1) Defense-in-depth for cases we hadn't thought about
            // 2) Deal with cases like -MaxMarkStackPageCount:1 which can still hang without the fail-fast
            MarkStack_OOM_unrecoverable_error();
        }

        impl_->auto_heap_.Rescan(RescanFlags_None);

        DebugOnly(this->isProcessingRescan = false);

        this->ProcessMark(false);

        // Process any tracked objects we found
        if (!this->inPartialCollectMode) {
            ProcessTrackedObjects();
        }

        // Drain the mark stack along with any required DOM wrapper tracing.
        if (this->needExternalWrapperTracing) {
            this->FinishWrapperObjectTracing();
        } else {
            this->ProcessMark(false);
        }

        iterations++;
    } while (this->NeedOOMRescan());

    Assert(!impl_->mark_context_.GetPageAllocator()->DisableAllocationOutOfMemory());
    Assert(!impl_->parallel_mark_context1_.GetPageAllocator()->DisableAllocationOutOfMemory());
    Assert(!impl_->parallel_mark_context2_.GetPageAllocator()->DisableAllocationOutOfMemory());
    Assert(!impl_->parallel_mark_context3_.GetPageAllocator()->DisableAllocationOutOfMemory());
    CUSTOM_PHASE_PRINT_TRACE1(GetRecyclerFlagsTable(), Js::RecyclerPhase, u"EndMarkOnLowMemory iterations: %d\n",
                              iterations);

    Assert(this->clientTrackedObjectList.Empty());
    Assert(!this->DoQueueTrackedObject());
    this->inEndMarkOnLowMemory = false;
    if (this->inPartialCollectMode) {
        this->FinishPartialCollect();
    }
}

#if DBG
bool Recycler::IsMarkStackEmpty() {
    return (impl_->mark_context_.IsEmpty() && impl_->parallel_mark_context1_.IsEmpty() &&
            impl_->parallel_mark_context2_.IsEmpty() && impl_->parallel_mark_context3_.IsEmpty());
}
#endif

bool Recycler::HasPendingMarkObjects() const {
    return impl_->mark_context_.HasPendingMarkObjects() || impl_->parallel_mark_context1_.HasPendingMarkObjects() ||
        impl_->parallel_mark_context2_.HasPendingMarkObjects() ||
        impl_->parallel_mark_context3_.HasPendingMarkObjects();
}

bool Recycler::HasPendingTrackObjects() const {
    return impl_->mark_context_.HasPendingTrackObjects() || impl_->parallel_mark_context1_.HasPendingTrackObjects() ||
        impl_->parallel_mark_context2_.HasPendingTrackObjects() ||
        impl_->parallel_mark_context3_.HasPendingTrackObjects();
}

bool Recycler::QueueTrackedObject(FinalizableObject *trackableObject) {
    return impl_->mark_context_.AddTrackedObject(trackableObject);
}

bool Recycler::FindImplicitRootObject(void *candidate, RecyclerHeapObjectInfo &heapObject) {
    HeapBlock *heapBlock = FindHeapBlock(candidate);
    if (heapBlock == nullptr) {
        return false;
    }

    if (heapBlock->GetHeapBlockType() < HeapBlock::HeapBlockType::SmallAllocBlockTypeCount) {
        return static_cast<SmallHeapBlock *>(heapBlock)->FindImplicitRootObject(candidate, this, heapObject);
    } else if (!heapBlock->IsLargeHeapBlock()) {
        return static_cast<MediumHeapBlock *>(heapBlock)->FindImplicitRootObject(candidate, this, heapObject);
    } else {
        return static_cast<LargeHeapBlock *>(heapBlock)->FindImplicitRootObject(candidate, this, heapObject);
    }
}

bool Recycler::FindHeapObject(void *candidate, FindHeapObjectFlags flags, RecyclerHeapObjectInfo &heapObject) {
    HeapBlock *heapBlock = FindHeapBlock(candidate);
    return heapBlock && heapBlock->FindHeapObject(candidate, this, flags, heapObject);
}

bool Recycler::FindHeapObjectWithClearedAllocators(void *candidate, RecyclerHeapObjectInfo &heapObject) {
    // Heap enum has some case where it allocates, so we can't assert
    Assert(impl_->auto_heap_.AllocatorsAreEmpty() || this->isHeapEnumInProgress);
    return FindHeapObject(candidate, FindHeapObjectFlags_ClearedAllocators, heapObject);
}

void *Recycler::GetRealAddressFromInterior(void *candidate) {
    HeapBlock *heapBlock = impl_->heap_block_map_.GetHeapBlock(candidate);
    if (heapBlock == NULL) {
        return NULL;
    }
    return heapBlock->GetRealAddressFromInterior(candidate);
}

/*------------------------------------------------------------------------------------------------
 * Sweep
 *------------------------------------------------------------------------------------------------*/

bool Recycler::Sweep(size_t rescanRootBytes, bool concurrent, bool adjustPartialHeuristics) {
    Assert(!this->hasBackgroundFinishPartial);

    if (!this->enableConcurrentSweep) {
        concurrent = false;
    }

    impl_->recycler_sweep_manager_instance_.BeginSweep(this, rescanRootBytes, adjustPartialHeuristics);

    this->SweepHeap(concurrent, *recyclerSweepManager);
    if (concurrent) {
    } else {
        recyclerSweepManager->FinishSweep();
        recyclerSweepManager->EndSweep();
    }

    this->SetCollectionState(CollectionStatePostSweepRedeferralCallback);
    // Note that PostSweepRedeferralCallback can't have exception escape.
    collectionWrapper->PostSweepRedeferralCallBack();

    if (concurrent) {
        bool needForceForground = !StartConcurrent(CollectionStateConcurrentSweep);

        if (needForceForground) {
            // Failed to spawn the concurrent sweep.
            // Instead, force the concurrent sweep to happen right here in thread.
            this->SetCollectionState(CollectionStateConcurrentSweep);

            DoBackgroundWork(true);
            // Continue as if the concurrent sweep were executing
            // Next time we check for completion, we will finish the sweep just as if it had happened out of thread.
        }

        return true;
    }

    return false;
}

CollectedRecyclerWeakRefHeapBlock CollectedRecyclerWeakRefHeapBlock::Instance;

void Recycler::SweepWeakReference() {

    // REVIEW: Clean up the weak reference map concurrently?
    bool hasCleanup = false;
    impl_->weak_reference_map_.Map([&hasCleanup](RecyclerWeakReferenceBase *weakRef) -> bool {
        if (!weakRef->weakRefHeapBlock->TestObjectMarkedBit(weakRef)) {
            hasCleanup = true;

            // Remove
            return false;
        }

        if (!weakRef->strongRefHeapBlock->TestObjectMarkedBit(weakRef->strongRef)) {
            hasCleanup = true;
            weakRef->strongRef = nullptr;

            // Put in a dummy heap block so that we can still do the isPendingConcurrentSweep check first.
            weakRef->strongRefHeapBlock = &CollectedRecyclerWeakRefHeapBlock::Instance;

            // Remove
            return false;
        }

        return true;
    });

    auto edIt = impl_->weak_reference_region_list_.GetEditingIterator();
    while (edIt.Next()) {
        RecyclerWeakReferenceRegion region = edIt.Data();
        // We want to see if user code has any reference to the region, if not, we can free the whole thing
        if (!region.GetHeapBlock()->TestObjectMarkedBit(region.GetPtr())) {
            edIt.RemoveCurrent();
            hasCleanup = true;
            continue;
        }

        // The region is referenced, clean up any stale weak references
        RecyclerWeakReferenceRegionItem<void *> *refs = region.GetPtr();
        for (size_t i = 0; i < region.GetCount(); ++i) {
            RecyclerWeakReferenceRegionItem<void *> &ref = refs[i];
            if (ref.ptr == nullptr) {
                continue;
            }

            if ((reinterpret_cast<uintptr_t>(ref.heapBlock) & 0x1) == 0x1) {
                // Background thread marked this ref. Unmark it, and keep it
                ref.heapBlock = reinterpret_cast<HeapBlock *>(reinterpret_cast<uintptr_t>(ref.heapBlock) & ~0x1);
                continue;
            }

            if (ref.heapBlock == nullptr) {
                HeapBlock *block = this->FindHeapBlock(ref.ptr);
                if (block == nullptr) {
                    // This is not a real reference
                    AssertMsg(false, "WeakReferenceRegionItems should only contain recycler references");
                    continue;
                } else {
                    ref.heapBlock = block;
                }
            }

            if (!ref.heapBlock->TestObjectMarkedBit(ref)) {
                ref.ptr = nullptr;
                ref.heapBlock = nullptr;
                hasCleanup = true;
            }
        }
    }

    this->weakReferenceCleanupId += hasCleanup;
}

void Recycler::SweepHeap(bool concurrent, RecyclerSweepManager &recyclerSweepManager) {
    Assert(!this->hasPendingDeleteGuestArena);
    Assert(!this->isHeapEnumInProgress);

    Assert(!this->DoQueueTrackedObject());
    if (concurrent) {
        SetCollectionState(CollectionStateSetupConcurrentSweep);

        impl_->auto_heap_.StartQueueZeroPage();
    } else {
        Assert(!concurrent);
        SetCollectionState(CollectionStateSweep);
    }

    this->SweepWeakReference();

    impl_->auto_heap_.FinalizeAndSweep(recyclerSweepManager, concurrent);

    if (concurrent) {
        impl_->auto_heap_.StopQueueZeroPage();
    } else {
        Assert(!impl_->auto_heap_.HasZeroQueuedPages());
    }
}

void Recycler::BackgroundFinishPartialCollect(RecyclerSweepManager *recyclerSweepManager) {
    Assert(this->inPartialCollectMode);
    Assert(recyclerSweepManager != nullptr && recyclerSweepManager->IsBackground());
    this->hasBackgroundFinishPartial = true;
    this->impl_->auto_heap_.FinishPartialCollect(recyclerSweepManager);
    this->inPartialCollectMode = false;
}

void Recycler::DisposeObjects() {
    Assert(this->allowDispose && this->hasDisposableObject && !this->inDispose);
    Assert(!isHeapEnumInProgress);
    ASYNC_HOST_OPERATION_START(collectionWrapper);

    this->inDispose = true;

    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase)) {
        Output::Print(u"Disposing objects\n");
    }

    // Disable dispose within this method, restore it when we're done
    AutoRestoreValue<bool> disableDispose(&this->allowDispose, false);

    this->collectionWrapper->PreDisposeObjectsCallBack();

    // Scope timestamp to just dispose
    {
        AUTO_TIMESTAMP(dispose);
        impl_->auto_heap_.DisposeObjects();
    }

    Assert(this->inDispose);

    this->inDispose = false;

    ASYNC_HOST_OPERATION_END(collectionWrapper);
}

bool Recycler::FinishDisposeObjects() {
    CUSTOM_PHASE_PRINT_TRACE1(GetRecyclerFlagsTable(), Js::DisposePhase,
                              u"[Dispose] AllowDispose in FinishDisposeObject: %d\n", this->allowDispose);

    if (this->hasDisposableObject && this->allowDispose) {
        CUSTOM_PHASE_PRINT_TRACE1(GetRecyclerFlagsTable(), Js::DisposePhase,
                                  u"[Dispose] FinishDisposeObject, calling Dispose: %d\n", this->allowDispose);
#ifdef RECYCLER_TRACE
        CollectionParam savedCollectionParam = collectionParam;
#endif
        DisposeObjects();
#ifdef RECYCLER_TRACE
        collectionParam = savedCollectionParam;
#endif
        // FinishDisposeObjects is always called either during a collection,
        // or we will check the NeedExhaustiveRepeatCollect(), so no need to check it here
        return true;
    }

#ifdef RECYCLER_TRACE
    if (!this->inDispose && this->hasDisposableObject && GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase)) {
        Output::Print(u"%04X> RC(%p): %s %d\n", this->mainThreadId, this, u"Dispose object delayed",
                      static_cast<CollectionState>(this->collectionState));
    }
#endif
    return false;
}

template bool Recycler::FinishDisposeObjectsNow<FinishDispose>();
template bool Recycler::FinishDisposeObjectsNow<FinishDisposeTimed>();

template <CollectionFlags flags>
bool Recycler::FinishDisposeObjectsNow() {
    if (inDisposeWrapper) {
        return false;
    }

    return FinishDisposeObjectsWrapped<flags>();
}

template <CollectionFlags flags>
inline bool Recycler::FinishDisposeObjectsWrapped() {
    const BOOL allowDisposeFlag = flags & CollectOverride_AllowDispose;

    if (allowDisposeFlag) {
        // Disposing objects can have reentrancy, make sure there is no reentrancy lock when calling Dispose
        DebugOnly(collectionWrapper->CheckJsReentrancyOnDispose());
        if (this->NeedDispose()) {
            if ((flags & CollectHeuristic_TimeIfScriptActive) == CollectHeuristic_TimeIfScriptActive) {
                if (!this->NeedDisposeTimed()) {
                    return false;
                }
            }

            this->allowDispose = true;
            this->inDisposeWrapper = true;

#ifdef RECYCLER_TRACE
            if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase)) {
                Output::Print(u"%04X> RC(%p): %s\n", this->mainThreadId, this, u"Process delayed dispose object");
            }
#endif

            collectionWrapper->DisposeObjects(this);

            // Dispose may get into message loop and cause a reentrant GC. If those don't allow reentrant
            // it will get added to a pending collect request.

            // FinishDisposedObjectsWrapped/DisposeObjectsWrapped is called at a place that might not be during a
            // collection and won't check NeedExhaustiveRepeatCollect(), need to check it here to honor those requests

            if (!this->CollectionInProgress() && NeedExhaustiveRepeatCollect() &&
                ((flags & CollectOverride_NoExhaustiveCollect) != CollectOverride_NoExhaustiveCollect)) {
#ifdef RECYCLER_TRACE
                CaptureCollectionParam(static_cast<CollectionFlags>(flags & ~CollectMode_Partial), true);
#endif
                DoCollectWrapped(static_cast<CollectionFlags>(flags & ~CollectMode_Partial));
            }

            this->inDisposeWrapper = false;
            return true;
        }
    }
    return false;
}

/*------------------------------------------------------------------------------------------------
 * Collect
 *------------------------------------------------------------------------------------------------*/
BOOL Recycler::CollectOnAllocatorThread() {
    auto span = chakra::Span::create("Recycler::CollectOnAllocatorThread");

    Assert(!inPartialCollectMode);
#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::GarbageCollectPhase);
#endif

    this->Mark();

    // Partial collect mode is not re-enabled after a non-partial in-thread GC because partial GC heuristics are not
    // adjusted after a full in-thread GC. Enabling partial collect mode causes partial GC heuristics to be reset before
    // the next full in-thread GC, thereby allowing partial GC to kick in more easily without being able to adjust
    // heuristics after the full GCs. Until we have a way of adjusting partial GC heuristics after a full in-thread GC,
    // once partial collect mode is turned off, it will remain off until a concurrent GC happens
    this->Sweep();

    FinishCollection();
    return true;
}

// Explicitly instantiate all possible modes

template BOOL Recycler::CollectNow<CollectOnScriptIdle>();
template BOOL Recycler::CollectNow<CollectOnScriptExit>();
template BOOL Recycler::CollectNow<CollectOnAllocation>();
template BOOL Recycler::CollectNow<CollectOnTypedArrayAllocation>();
template BOOL Recycler::CollectNow<CollectOnScriptCloseNonPrimary>();
template BOOL Recycler::CollectNow<CollectExhaustiveCandidate>();
template BOOL Recycler::CollectNow<CollectNowConcurrent>();
template BOOL Recycler::CollectNow<CollectNowExhaustive>();
template BOOL Recycler::CollectNow<CollectNowDecommitNowExplicit>();
template BOOL Recycler::CollectNow<CollectNowPartial>();
template BOOL Recycler::CollectNow<CollectNowConcurrentPartial>();
template BOOL Recycler::CollectNow<CollectNowForceInThread>();
template BOOL Recycler::CollectNow<CollectNowForceInThreadExternal>();
template BOOL Recycler::CollectNow<CollectNowForceInThreadExternalNoStack>();
template BOOL Recycler::CollectNow<CollectNowForceInThreadExternalExhaustive>();
template BOOL Recycler::CollectNow<CollectNowForceInThreadExternalExhaustiveNoStack>();
template BOOL Recycler::CollectNow<CollectOnRecoverFromOutOfMemory>();
template BOOL Recycler::CollectNow<CollectNowDefault>();
template BOOL Recycler::CollectNow<CollectOnSuspendCleanup>();
template BOOL Recycler::CollectNow<CollectNowDefaultLSCleanup>();

template BOOL Recycler::CollectNow<CollectNowExhaustiveSkipStack>();

template <CollectionFlags flags>
BOOL Recycler::CollectNow() {
    // Force-in-thread cannot be concurrent or partial
    static_assert((flags & CollectOverride_ForceInThread) == 0 ||
                  (flags & (CollectMode_Concurrent | CollectMode_Partial)) == 0);

    // Collections not allowed when the recycler is currently executing the PostCollectionCallback
    if (this->IsAllocatableCallbackState()) {
        return false;
    }

    if ((disableCollection && (flags & CollectOverride_Explicit) == 0) || isShuttingDown) {
        Assert(collectionState == CollectionStateNotCollecting || collectionState == CollectionStateExit ||
               this->isShuttingDown);
        return false;
    }

    if (flags & CollectOverride_ExhaustiveCandidate) {
        return CollectWithExhaustiveCandidate<flags>();
    }

    return CollectInternal<flags>();
}

template <CollectionFlags flags>
BOOL Recycler::GetPartialFlag() {
#pragma prefast(suppress : 6313, "flags is a template parameter and can be 0")
    return (flags & CollectMode_Partial) && inPartialCollectMode;
}

template <CollectionFlags flags>
BOOL Recycler::CollectWithExhaustiveCandidate() {
    Assert(flags & CollectOverride_ExhaustiveCandidate);

    // Currently we don't have any exhaustive candidate that has heuristic.
    Assert((flags & CollectHeuristic_Mask & ~CollectHeuristic_Never) == 0);

    this->hasExhaustiveCandidate = true;

    if (flags & CollectHeuristic_Never) {
        // This is just an exhaustive candidate notification. Don't trigger a GC.
        return false;
    }

    // Continue with the GC heuristic
    return CollectInternal<flags>();
}

template <CollectionFlags flags>
BOOL Recycler::CollectInternal() {
    // CollectHeuristic_Never flag should only be used with exhaustive candidate
    Assert((flags & CollectHeuristic_Never) == 0);

    // If we're in a re-entrant state, we want to allow GC to be triggered only
    // from allocation (or trigger points with AllowReentrant). This is to minimize
    // the number of reentrant GCs
    if ((flags & CollectOverride_AllowReentrant) == 0 && this->inDispose) {
        return false;
    }

#ifdef RECYCLER_TRACE
    CaptureCollectionParam(flags);
#endif

    const BOOL concurrent = flags & CollectMode_Concurrent;
    const BOOL finishConcurrent = flags & CollectOverride_FinishConcurrent;

    // If we priority boosted, we should try to finish it every chance we get
    // Otherwise, we should finishing it if we are not doing a concurrent GC,
    // or the flags tell us to always try to finish a concurrent GC (CollectOverride_FinishConcurrent)
    if ((!concurrent || finishConcurrent || priorityBoost) && this->CollectionInProgress()) {
        return TryFinishConcurrentCollect<flags>();
    }

    if (flags & CollectHeuristic_Mask) {
        // Check some heuristics first before starting a collection
        return CollectWithHeuristic<flags>();
    }

    // Start a collection now.
    return Collect<flags>();
}

template <CollectionFlags flags>
BOOL Recycler::CollectWithHeuristic() {
    // CollectHeuristic_Never flag should only be used with exhaustive candidate
    Assert((flags & CollectHeuristic_Never) == 0);

    BOOL isScriptContextCloseGCPending = FALSE;
    const BOOL allocSize = flags & CollectHeuristic_AllocSize;
    const BOOL timedIfScriptActive = flags & CollectHeuristic_TimeIfScriptActive;
    const BOOL timedIfInScript = flags & CollectHeuristic_TimeIfInScript;
    const BOOL timed =
        (timedIfScriptActive && isScriptActive) || (timedIfInScript && isInScript) || (flags & CollectHeuristic_Time);

    if ((flags & CollectOverride_CheckScriptContextClose) != 0) {
        isScriptContextCloseGCPending = this->collectionWrapper->GetIsScriptContextCloseGCPending();
    }

    // If there is a script context close GC pending, we need to do a GC regardless
    // Otherwise, we should check the heuristics to see if a GC is necessary
    if (!isScriptContextCloseGCPending) {
        if (GetPartialFlag<flags>()) {
            Assert(enablePartialCollect);
            Assert(allocSize);
            Assert(this->uncollectedNewPageCountPartialCollect >=
                       RecyclerSweepManager::MinPartialUncollectedNewPageCount &&
                   this->uncollectedNewPageCountPartialCollect <=
                       RecyclerHeuristic::Instance.MaxPartialUncollectedNewPageCount);

            // PARTIAL-GC-REVIEW: For now, we have only alloc size heuristic
            // Maybe improve this heuristic by looking at how many free pages are in the page allocator.
            if (impl_->auto_heap_.uncollectedNewPageCount > this->uncollectedNewPageCountPartialCollect) {
                return Collect<flags>();
            }
        }

        // allocation byte count heuristic, collect every 1 MB allocated
        if (allocSize && (impl_->auto_heap_.uncollectedAllocBytes < RecyclerHeuristic::UncollectedAllocBytesCollection())) {
            return FinishDisposeObjectsWrapped<flags>();
        }

        // time heuristic, allocate every 1000 clock tick, or 64 MB is allocated in a short time
        if (timed && (impl_->auto_heap_.uncollectedAllocBytes < RecyclerHeuristic::Instance.MaxUncollectedAllocBytes)) {
            uint currentTickCount = GetTickCount();
#ifdef RECYCLER_TRACE
            collectionParam.timeDiff = currentTickCount - tickCountNextCollection;
#endif
            if (static_cast<int>(tickCountNextCollection - currentTickCount) >= 0) {
                return FinishDisposeObjectsWrapped<flags>();
            }
        }
#ifdef RECYCLER_TRACE
        else {
            uint currentTickCount = GetTickCount();
            collectionParam.timeDiff = currentTickCount - tickCountNextCollection;
        }
#endif
    }

    // Passed all the heuristic, do some GC work, maybe
    return Collect<static_cast<CollectionFlags>(flags & ~CollectMode_Partial)>();
}

template <CollectionFlags flags>
BOOL Recycler::Collect() {
    if (this->CollectionInProgress()) {
        // If we are forced in thread, we can't be concurrent
        // If we are not concurrent we should have been handled before in CollectInternal and we shouldn't be here
        Assert((flags & CollectOverride_ForceInThread) == 0);
        Assert((flags & CollectMode_Concurrent) != 0);
        return TryFinishConcurrentCollect<flags>();
    }

    // We clear the flag indicating that there is a GC pending because
    // of script context close, since we're about to do a GC anyway,
    // since the current GC will suffice.
    this->collectionWrapper->ClearIsScriptContextCloseGCPending();

    SetupPostCollectionFlags<flags>();

    const BOOL partial = GetPartialFlag<flags>();
    CollectionFlags finalFlags = flags;
    if (!partial) {
        finalFlags = static_cast<CollectionFlags>(flags & ~CollectMode_Partial);
    }

    // ExecuteRecyclerCollectionFunction may cause exception. In which case, we may trigger the assert
    // in SetupPostCollectionFlags because we didn't reset the inExhausitvECollection variable if
    // an exception. Use this flag to disable it the assertion if exception occur
    DebugOnly(this->hasIncompleteDoCollect = true);

    {
        RECORD_TIMESTAMP(initialCollectionStartTime);
        return DoCollectWrapped(finalFlags);
    }
}

template <CollectionFlags flags>
void Recycler::SetupPostCollectionFlags() {
    // If we are not in a collection (collection in progress or in dispose), inExhaustiveCollection should not be set
    // Otherwise, we have missed an exhaustive collection.
    Assert(this->hasIncompleteDoCollect || this->CollectionInProgress() || this->inDispose ||
           (!this->inExhaustiveCollection && !this->inDecommitNowCollection));

    // Record whether we want to start exhaustive detection or do decommit now after GC
    const BOOL exhaustive = flags & CollectMode_Exhaustive;
    const BOOL decommitNow = flags & CollectMode_DecommitNow;
    const BOOL cacheCleanup = flags & CollectMode_CacheCleanup;

    if (decommitNow) {
        this->inDecommitNowCollection = true;
    }
    if (exhaustive) {
        this->inExhaustiveCollection = true;
    }
    if (cacheCleanup) {
        this->inCacheCleanupCollection = true;
    }
}

BOOL Recycler::DoCollectWrapped(CollectionFlags flags) {
    this->skipStack = ((flags & CollectOverride_SkipStack) != 0);
    DebugOnly(this->isConcurrentGCOnIdle = (flags == CollectOnScriptIdle));

    this->allowDispose = (flags & CollectOverride_AllowDispose) == CollectOverride_AllowDispose;
    BOOL collected = collectionWrapper->ExecuteRecyclerCollectionFunction(this, &Recycler::DoCollect, flags);

    Assert(IsConcurrentExecutingState() || IsConcurrentSweepState() || IsConcurrentFinishedState() ||
           !CollectionInProgress());

    return collected;
}

bool Recycler::NeedExhaustiveRepeatCollect() const {
    return this->inExhaustiveCollection && this->hasExhaustiveCandidate;
}

BOOL Recycler::DoCollect(CollectionFlags flags) {
    // ExecuteRecyclerCollectionFunction may cause exception. In which case, we may trigger the assert
    // in SetupPostCollectionFlags because we didn't reset the inExhaustiveCollection variable if
    // an exception. We are not in DoCollect, there shouldn't be any more exception. Reset the flag
    DebugOnly(this->hasIncompleteDoCollect = false);

#ifdef RECYCLER_MEMORY_VERIFY
    this->Verify(Js::RecyclerPhase);
#endif
#ifdef RECYCLER_FINALIZE_CHECK
    this->VerifyFinalize();
#endif
    BOOL partial = flags & CollectMode_Partial;

#ifdef RECYCLER_DUMP_OBJECT_GRAPH
    if (dumpObjectOnceOnCollect || GetRecyclerFlagsTable().DumpObjectGraphOnCollect) {
        DumpObjectGraph();
        dumpObjectOnceOnCollect = false;

        // Can't do a partial collect if DumpObjectGraph is set since it'll call FinishPartial
        // which will set inPartialCollectMode to false.
        partial = false;
    }
#endif
    const bool concurrent = (flags & CollectMode_Concurrent) != 0;
    const BOOL forceInThread = flags & CollectOverride_ForceInThread;

    // Flush the pending dispose objects first if dispose is allowed
    Assert(!this->CollectionInProgress());
    Assert(this->backgroundFinishMarkCount == 0);

    bool collected = FinishDisposeObjects();

    do {
        INC_TIMESTAMP_FIELD(exhaustiveRepeatedCount);
        RECORD_TIMESTAMP(currentCollectionStartTime);

        // DisposeObject may call script again and start another GC, so we may still be in concurrent GC state

        if (this->CollectionInProgress()) {
            Assert(this->IsConcurrentState());
            Assert(collected);

            if (forceInThread) {
                return this->FinishConcurrentCollect(flags);
            }

            return true;
        }
        Assert(this->backgroundFinishMarkCount == 0);

#if DBG || defined RECYCLER_TRACE
        collectionCount++;
#endif
        this->SetCollectionState(Collection_PreCollection);
        collectionWrapper->PreCollectionCallBack(flags);
        this->SetCollectionState(CollectionStateNotCollecting);

        hasExhaustiveCandidate = false; // reset the candidate detection

#ifdef RECYCLER_STATS
        RecyclerCollectionStats oldCollectionStats = collectionStats;
        memset(&collectionStats, 0, sizeof(RecyclerCollectionStats));
        this->collectionStats.startCollectAllocBytes = impl_->auto_heap_.uncollectedAllocBytes;
        this->collectionStats.startCollectNewPageCount = impl_->auto_heap_.uncollectedNewPageCount;
        this->collectionStats.uncollectedNewPageCountPartialCollect = this->uncollectedNewPageCountPartialCollect;
#endif

        if (partial) {
            Assert(!forceInThread);
#ifdef RECYCLER_STATS
            // We are only doing a partial GC, copy some old stats
            collectionStats.finalizeCount = oldCollectionStats.finalizeCount;
            memcpy(collectionStats.heapBlockCount, oldCollectionStats.smallNonLeafHeapBlockPartialUnusedCount,
                   sizeof(oldCollectionStats.smallNonLeafHeapBlockPartialUnusedCount));
            memcpy(collectionStats.heapBlockFreeByteCount, oldCollectionStats.smallNonLeafHeapBlockPartialUnusedBytes,
                   sizeof(oldCollectionStats.smallNonLeafHeapBlockPartialUnusedBytes));
            memcpy(collectionStats.smallNonLeafHeapBlockPartialUnusedCount,
                   oldCollectionStats.smallNonLeafHeapBlockPartialUnusedCount,
                   sizeof(oldCollectionStats.smallNonLeafHeapBlockPartialUnusedCount));
            memcpy(collectionStats.smallNonLeafHeapBlockPartialUnusedBytes,
                   oldCollectionStats.smallNonLeafHeapBlockPartialUnusedBytes,
                   sizeof(oldCollectionStats.smallNonLeafHeapBlockPartialUnusedBytes));
#endif
            Assert(enablePartialCollect && inPartialCollectMode);

            if (!this->PartialCollect(concurrent)) {
                return collected;
            }
            // This disable partial if we do a repeated exhaustive GC
            partial = false;
            collected = true;
            continue;
        }

        // Not doing partial collect, we should decommit on finish collect
        decommitOnFinish = true;

        if (inPartialCollectMode) {
            // finish the partial collect first
            FinishPartialCollect();

            // Old heap block with free object is made available, count that as being collected
            collected = true;
            // PARTIAL-GC-CONSIDER: should we just pretend we did a GC, since we have made the free listed object
            // available to be used, instead of starting off another GC?
        }

        bool skipConcurrent = false;

        // If the below flag is passed in, skip doing a non-blocking concurrent collect. Instead,
        // we will do a blocking concurrent collect, which is basically an in-thread GC
        skipConcurrent = GetRecyclerFlagsTable().ForceBlockingConcurrentCollect;

        // We are about to start a collection. Reset our heuristic counters now, so that
        // any allocations that occur during concurrent collection count toward the next collection's threshold.
        ResetHeuristicCounters();

        if (concurrent && !skipConcurrent) {
            Assert(!forceInThread);
            if (enableConcurrentMark) {
                if (StartBackgroundMarkCollect()) {
                    // Tell the caller whether we have finish a collection and there maybe free object to reuse
                    return collected;
                }

                // Either ResetWriteWatch failed or the thread service failed
                // So concurrent mark is disabled, at least for now
            }

            if (enableConcurrentSweep) {
                if (StartConcurrentSweepCollect()) {
                    collected = true;
                    continue;
                }

                // out of memory during collection
                return collected;
            }

            // concurrent collection failed, default back to non-concurrent collection
        }

        if (!forceInThread && enableConcurrentMark) {
            if (!CollectOnConcurrentThread()) {
                // time out or out of memory during collection
                return collected;
            }
        } else {
            if (!CollectOnAllocatorThread()) {
                // out of memory during collection
                return collected;
            }
        }

        collected = true;
#ifdef RECYCLER_TRACE
        collectionParam.repeat = true;
#endif
    } while (this->NeedExhaustiveRepeatCollect());

    // DisposeObject may call script again and start another GC, so we may still be in concurrent GC state

    if (this->CollectionInProgress()) {
        Assert(this->IsConcurrentState());
        Assert(collected);
        return true;
    }

    EndCollection();

    // Tell the caller whether we have finish a collection and there maybe free object to reuse
    return collected;
}

void Recycler::EndCollection() {
    Assert(this->backgroundFinishMarkCount == 0);
    Assert(!this->CollectionInProgress());

    // no more collection is requested, we can turn exhaustive back off
    this->inExhaustiveCollection = false;
    if (this->inDecommitNowCollection || CUSTOM_CONFIG_FLAG(GetRecyclerFlagsTable(), ForceDecommitOnCollect)) {
#ifdef RECYCLER_TRACE
        if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase)) {
            Output::Print(u"%04X> RC(%p): %s\n", this->mainThreadId, this, u"Decommit now");
        }
#endif
        impl_->auto_heap_.DecommitNow();
        this->inDecommitNowCollection = false;
    }

    RECORD_TIMESTAMP(lastCollectionEndTime);
}

bool Recycler::PartialCollect(bool concurrent) {
    auto span = chakra::Span::create("Recycler::PartialCollect");

    Assert(IsMarkStackEmpty());
    Assert(this->inPartialCollectMode);
    Assert(collectionState == CollectionStateNotCollecting);
    // Rescan again
    this->SetCollectionState(CollectionStateRescanFindRoots);
    if (concurrent && enableConcurrentMark && this->partialConcurrentNextCollection) {
        this->PrepareBackgroundFindRoots();
        if (StartConcurrent(CollectionStateConcurrentFinishMark)) {
#ifdef RECYCLER_TRACE
            PrintCollectTrace(Js::ConcurrentPartialCollectPhase);
#endif
            return false;
        }
        this->RevertPrepareBackgroundFindRoots();
    }

#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::PartialCollectPhase);
#endif

    bool needConcurrentSweep = false;
    size_t rescanRootBytes = FinishMark(INFINITE);
    Assert(rescanRootBytes != Recycler::InvalidScanRootBytes);

    needConcurrentSweep = this->Sweep(rescanRootBytes, concurrent, true);

    // Only reset the new page counter
    impl_->auto_heap_.uncollectedNewPageCount = 0;

    // Finish collection
    FinishCollection(needConcurrentSweep);
    return true;
}

void Recycler::ProcessClientTrackedObjects() {
    Assert(this->inPartialCollectMode);
    Assert(!this->DoQueueTrackedObject());

    if (!this->clientTrackedObjectList.Empty()) {
        SListBase<void *>::Iterator iter(&this->clientTrackedObjectList);
        while (iter.Next()) {
            auto &reference = iter.Data();
            this->TryMarkNonInterior(reference, &reference /* parentReference */); // Reference to inside the node
            RECYCLER_STATS_INC(this, clientTrackedObjectCount);
        }

        this->clientTrackedObjectList.Clear(&this->impl_->client_tracked_object_allocator_);
    }
}

void Recycler::ClearPartialCollect() {
    Assert(!this->DoQueueTrackedObject());
    this->impl_->auto_heap_.unusedPartialCollectFreeBytes = 0;
    this->partialUncollectedAllocBytes = 0;
    this->clientTrackedObjectList.Clear(&this->impl_->client_tracked_object_allocator_);
    this->uncollectedNewPageCountPartialCollect = static_cast<size_t>(-1);
}

void Recycler::FinishPartialCollect(RecyclerSweepManager *recyclerSweepManager) {
    Assert(recyclerSweepManager == nullptr || !recyclerSweepManager->IsBackground());
    Assert(inPartialCollectMode);
    Assert(!this->DoQueueTrackedObject());

    impl_->auto_heap_.FinishPartialCollect(recyclerSweepManager);
    this->inPartialCollectMode = false;
    ClearPartialCollect();
}

void Recycler::EnsureNotCollecting() {
    FinishConcurrent<ForceFinishCollection>();
    Assert(!this->CollectionInProgress());
}

void Recycler::EnumerateObjects(ObjectInfoBits infoBits, void (*CallBackFunction)(void *address, size_t size)) {
    // Make sure we are not collecting
    EnsureNotCollecting();

    // We are updating the free bit vector, messing up the partial collection state.
    // Just get out of partial collect mode
    // GC-CONSIDER: consider adding an option in FinishConcurrent to not get into partial collect mode during sweep.
    if (inPartialCollectMode) {
        FinishPartialCollect();
    }

    impl_->auto_heap_.EnumerateObjects(infoBits, CallBackFunction);
    // GC-TODO: Explicit heap?
}

BOOL Recycler::IsMarkState() const { return (collectionState & Collection_Mark); }

BOOL Recycler::IsFindRootsState() const { return (collectionState & Collection_FindRoots); }

#if DBG
BOOL Recycler::IsReentrantState() const { return !this->CollectionInProgress() || this->IsConcurrentState(); }
#endif

size_t Recycler::BackgroundRescan(RescanFlags rescanFlags) {
    Assert(!this->isProcessingRescan);

    DebugOnly(this->isProcessingRescan = true);

    impl_->pending_write_barrier_block_map_.LockResize();
    impl_->pending_write_barrier_block_map_.Map(
        [](void *address, size_t size) { RecyclerWriteBarrierManager::WriteBarrier(address, size); });
    impl_->pending_write_barrier_block_map_.UnlockResize();

    size_t rescannedPageCount = impl_->heap_block_map_.Rescan(this, ((rescanFlags & RescanFlags_ResetWriteWatch) != 0));

    rescannedPageCount += impl_->auto_heap_.Rescan(rescanFlags);

    this->backgroundRescanCount++;

    if (!this->NeedOOMRescan()) {
        if ((rescanFlags & RescanFlags_ResetWriteWatch) != 0) {
            DebugOnly(this->isProcessingRescan = false);
        }

        return rescannedPageCount;
    }

    DebugOnly(this->isProcessingRescan = false);

    return Recycler::InvalidScanRootBytes;
}

void Recycler::BackgroundResetWriteWatchAll() { impl_->heap_block_map_.ResetDirtyPages(this); }

size_t Recycler::FinishMarkRescan(bool background) {

    RescanFlags const flags = (background ? RescanFlags_ResetWriteWatch : RescanFlags_None);

#if DBG
    Assert(!this->isProcessingRescan);
    this->isProcessingRescan = true;
#endif

    size_t scannedPageCount = impl_->heap_block_map_.Rescan(this, ((flags & RescanFlags_ResetWriteWatch) != 0));

    scannedPageCount += impl_->auto_heap_.Rescan(flags);

    DebugOnly(this->isProcessingRescan = false);

    return scannedPageCount;
}

void Recycler::ProcessTrackedObjects() {
    Assert(this->clientTrackedObjectList.Empty());
    Assert(!this->inPartialCollectMode);
    Assert(this->DoQueueTrackedObject());

    this->queueTrackedObject = false;
    DebugOnly(this->isProcessingTrackedObjects = true);

    impl_->mark_context_.ProcessTracked();

    // If we did a parallel mark, we need to process any queued tracked objects from the parallel mark stack as well.
    // If we didn't, this will do nothing.
    impl_->parallel_mark_context1_.ProcessTracked();
    impl_->parallel_mark_context2_.ProcessTracked();
    impl_->parallel_mark_context3_.ProcessTracked();

    DebugOnly(this->isProcessingTrackedObjects = false);
}

BOOL Recycler::RequestConcurrentWrapperCallback() {
    Assert(!IsConcurrentExecutingState() && !IsConcurrentSweepState());

    // Save the original collection state
    CollectionState oldState = this->collectionState;

    // Get the background thread to start the callback
    if (StartConcurrent(CollectionStateConcurrentWrapperCallback)) {
        // Wait for the callback to complete
        WaitForConcurrentThread(INFINITE, RecyclerWaitReason::RequestConcurrentCallbackWrapper);

        // The state must not change back until we restore the original state
        Assert(collectionState == CollectionStateConcurrentWrapperCallback);
        this->SetCollectionState(oldState);

        return true;
    }
    return false;
}

/*------------------------------------------------------------------------------------------------
 * Concurrent
 *------------------------------------------------------------------------------------------------*/
BOOL Recycler::CollectOnConcurrentThread() {
    auto span = chakra::Span::create("Recycler::CollectOnConcurrentThread");

    Assert(!inPartialCollectMode);
#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::ThreadCollectPhase);
#endif
    // Synchronous concurrent mark
    if (!StartSynchronousBackgroundMark()) {
        return false;
    }

    const uint32_t waitTime = RecyclerHeuristic::FinishConcurrentCollectWaitTime(this->GetRecyclerFlagsTable());
    const BOOL waited = WaitForConcurrentThread(waitTime, RecyclerWaitReason::CollectOnConcurrentThread);
    if (!waited) {
#ifdef RECYCLER_TRACE
        if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase) ||
            GetRecyclerFlagsTable().Trace.IsEnabled(Js::ThreadCollectPhase)) {
            Output::Print(u"%04X> RC(%p): %s: %s\n", this->mainThreadId, this, Js::PhaseNames[Js::ThreadCollectPhase],
                          u"Timeout");
        }
#endif

        return false;
    }

    // If the concurrent thread was done within the time limit, there shouldn't be
    // any object needs to be rescanned
    // CONCURRENT-TODO: Optimize it so we don't rescan in the background if we are still waiting
    // GC-TODO: Unfortunately we can't assert this, as the background code gen thread may still
    // touch GC memory (e.g. FunctionBody), causing write watch and rescan
    // in the background.
    // Assert(markContext.Empty());
    DebugOnly(this->isProcessingRescan = false);

    this->SetCollectionState(CollectionStateMark);
    this->ProcessTrackedObjects();
    this->ProcessMark(false);
    this->EndMark();

    // Partial collect mode is not re-enabled after a non-partial in-thread GC because partial GC heuristics are not
    // adjusted after a full in-thread GC. Enabling partial collect mode causes partial GC heuristics to be reset before
    // the next full in-thread GC, thereby allowing partial GC to kick in more easily without being able to adjust
    // heuristics after the full GCs. Until we have a way of adjusting partial GC heuristics after a full in-thread GC,
    // once partial collect mode is turned off, it will remain off until a concurrent GC happens
    this->Sweep();
    FinishCollection();
    return true;
}

// explicit instantiation
template BOOL Recycler::FinishConcurrent<FinishConcurrentOnIdle>();
template BOOL Recycler::FinishConcurrent<FinishConcurrentOnIdleAtRoot>();
template BOOL Recycler::FinishConcurrent<FinishConcurrentDefault>();
template BOOL Recycler::FinishConcurrent<ForceFinishCollection>();

template <CollectionFlags flags>
BOOL Recycler::FinishConcurrent() {
    static_assert((flags &
                   ~(CollectOverride_AllowDispose | CollectOverride_ForceFinish | CollectOverride_ForceInThread |
                     CollectMode_Concurrent | CollectOverride_DisableIdleFinish | CollectOverride_BackgroundFinishMark |
                     CollectOverride_SkipStack | CollectOverride_FinishConcurrentTimeout)) == 0);

    if (this->CollectionInProgress()) {
        Assert(this->IsConcurrentEnabled());
        Assert(IsConcurrentState());

        const BOOL forceFinish = flags & CollectOverride_ForceFinish;

        if (forceFinish || !IsConcurrentExecutingState()) {
            if (this->IsConcurrentSweepState()) {
                // Help with the background thread to zero and flush zero pages
                // if we are going to wait anyways.
                impl_->auto_heap_.ZeroQueuedPages();
                impl_->auto_heap_.FlushBackgroundPages();
            }
#ifdef RECYCLER_TRACE
            collectionParam.finishOnly = true;
            collectionParam.flags = flags;
#endif
            // If SkipStack is provided, and we're not forcing the finish (i.e we're not in concurrent executing state)
            // then, it's fine to set the skipStack flag to true, so that during the in-thread find-roots, we'll skip
            // the stack scan
            this->skipStack = ((flags & CollectOverride_SkipStack) != 0) && !forceFinish;
#if DBG
            this->isFinishGCOnIdle = (flags == FinishConcurrentOnIdleAtRoot);
#endif

            return FinishConcurrentCollectWrapped(flags);
        }
    }

    return false;
}

template <CollectionFlags flags>
BOOL Recycler::TryFinishConcurrentCollect() {
    Assert(this->CollectionInProgress());

    RECYCLER_STATS_INC(this, finishCollectTryCount);

    SetupPostCollectionFlags<flags>();
    const BOOL concurrent = flags & CollectMode_Concurrent;
    [[maybe_unused]] const BOOL forceInThread = flags & CollectOverride_ForceInThread;

    Assert(this->IsConcurrentEnabled());
    Assert(IsConcurrentState() || IsCollectionDisabled());
    Assert(!concurrent || !forceInThread);
    if (concurrent && concurrentThread != NULL) {
        if (IsConcurrentExecutingState()) {
            if (!this->priorityBoost) {
                uint tickCount = GetTickCount();
                if ((impl_->auto_heap_.uncollectedAllocBytes >
                     RecyclerHeuristic::Instance.UncollectedAllocBytesConcurrentPriorityBoost) ||
                    (tickCount - this->tickCountStartConcurrent >
                     RecyclerHeuristic::PriorityBoostTimeout(this->GetRecyclerFlagsTable()))) {

#ifdef RECYCLER_TRACE
                    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase)) {
                        Output::Print(u"%04X> RC(%p): %s: ", this->mainThreadId, this, u"Set priority normal");
                        if (impl_->auto_heap_.uncollectedAllocBytes >
                            RecyclerHeuristic::Instance.UncollectedAllocBytesConcurrentPriorityBoost) {
                            Output::Print(u"AllocBytes=%d (Time=%d)\n", impl_->auto_heap_.uncollectedAllocBytes,
                                          tickCount - this->tickCountStartConcurrent);
                        } else {
                            Output::Print(u"Time=%d (AllocBytes=%d\n", tickCount - this->tickCountStartConcurrent,
                                          impl_->auto_heap_.uncollectedAllocBytes);
                        }
                    }
#endif
                    // Set it to a large number so we don't set the thread priority again
                    this->priorityBoost = true;

                    // The recycler thread hasn't come back in 5 seconds
                    // It either has a large object graph, or it is starving.
                    // Set the priority back to normal
                    SetThreadPriority(this->concurrentThread, THREAD_PRIORITY_NORMAL);
                }
            }

            return FinishDisposeObjectsWrapped<flags>();
        } else if ((flags & CollectOverride_FinishConcurrentTimeout) != 0) {
            uint tickCount = GetTickCount();

            // If we haven't gone past the time to call finish collection,
            // simply call FinishDisposeObjects and return
            // Otherwise, actually go ahead and call FinishConcurrentCollectWrapped
            // We do this only if this is a collection that allows finish concurrent to timeout
            // If not, by default, we finish the collection
            if (tickCount <= this->tickCountNextFinishCollection) {
                return FinishDisposeObjectsWrapped<flags>();
            }
        }
    }

    return FinishConcurrentCollectWrapped(flags);
}

BOOL Recycler::IsConcurrentMarkState() const {
    return (collectionState & Collection_ConcurrentMark) == Collection_ConcurrentMark;
}

BOOL Recycler::IsConcurrentMarkExecutingState() const {
    return (collectionState & (Collection_ConcurrentMark | Collection_ExecutingConcurrent)) ==
        (Collection_ConcurrentMark | Collection_ExecutingConcurrent);
}

BOOL Recycler::IsConcurrentResetMarksState() const { return collectionState == CollectionStateConcurrentResetMarks; }

BOOL Recycler::IsInThreadFindRootsState() const {
    CollectionState currentCollectionState = collectionState;
    return (currentCollectionState & Collection_FindRoots) &&
        (currentCollectionState != CollectionStateConcurrentFindRoots);
}

BOOL Recycler::IsConcurrentFindRootState() const { return collectionState == CollectionStateConcurrentFindRoots; }

BOOL Recycler::IsConcurrentExecutingState() const { return (collectionState & Collection_ExecutingConcurrent); }

BOOL Recycler::IsConcurrentSweepExecutingState() const {
    return (collectionState & (Collection_ConcurrentSweep | Collection_ExecutingConcurrent)) ==
        (Collection_ConcurrentSweep | Collection_ExecutingConcurrent);
}

BOOL Recycler::IsConcurrentSweepSetupState() const {
    return (collectionState & CollectionStateSetupConcurrentSweep) == CollectionStateSetupConcurrentSweep;
}

BOOL Recycler::IsConcurrentSweepState() const {
    {
        return this->collectionState == CollectionStateConcurrentSweep;
    }
}

BOOL Recycler::IsConcurrentState() const { return (collectionState & Collection_Concurrent); }

#if DBG
BOOL Recycler::IsConcurrentFinishedState() const { return (collectionState & Collection_FinishConcurrent); }
#endif

bool Recycler::InitializeConcurrent() {
    try {
        AUTO_NESTED_HANDLED_EXCEPTION_TYPE(ExceptionType_OutOfMemory);

        concurrentWorkDoneEvent = CreateEventW(FALSE, FALSE);
        if (concurrentWorkDoneEvent == nullptr) {
            throw Js::OutOfMemoryException();
        }

#if DBG_DUMP
        impl_->mark_context_.GetPageAllocator()->debugName = u"ConcurrentCollect";
#endif
        {
            concurrentIdleDecommitEvent = CreateEventW(FALSE, FALSE);
            if (concurrentIdleDecommitEvent == nullptr) {
                throw Js::OutOfMemoryException();
            }

            concurrentWorkReadyEvent = CreateEventW(FALSE, FALSE);
            if (concurrentWorkReadyEvent == nullptr) {
                throw Js::OutOfMemoryException();
            }
        }
    } catch (Js::OutOfMemoryException) {
        Assert(concurrentWorkReadyEvent == nullptr);
        if (concurrentWorkDoneEvent) {
            CloseHandle(concurrentWorkDoneEvent);
            concurrentWorkDoneEvent = nullptr;
        }
        if (concurrentIdleDecommitEvent) {
            CloseHandle(concurrentIdleDecommitEvent);
            concurrentIdleDecommitEvent = nullptr;
        }

        return false;
    }

    return true;
}

#pragma prefast(suppress : 6262, "Where this function is call should have ample of stack space")

bool Recycler::AbortConcurrent(bool restoreState) {
    Assert(!this->CollectionInProgress() || this->IsConcurrentState());

    // In case the thread already died, wait for that too
    HANDLE handle[2] = {concurrentWorkDoneEvent, concurrentThread};

    // Note, concurrentThread will be null if we have a threadService.
    Assert(concurrentThread != NULL);
    uint32_t handleCount = (concurrentThread == NULL ? 1 : 2);

    uint32_t ret = WAIT_OBJECT_0;
    if (this->IsConcurrentState()) {
        this->isAborting = true;

        if (this->concurrentThread != NULL) {
            SetThreadPriority(this->concurrentThread, THREAD_PRIORITY_NORMAL);
        }

        ret = WaitForMultipleObjectsEx(handleCount, handle, FALSE, INFINITE, FALSE);

        this->isAborting = false;

        Assert(this->IsConcurrentFinishedState() || ret == WAIT_OBJECT_0 + 1);

        if (ret == WAIT_OBJECT_0 && restoreState) {
            if (collectionState == CollectionStateRescanWait) {
                this->ResetMarkCollectionState();
            } else if (collectionState == CollectionStateTransferSweptWait) {
                // Make sure we don't do another GC after finishing this one.
                this->inExhaustiveCollection = false;

                // Let's just finish the sweep so that GC is in a consistent state, but don't run dispose

                // AbortConcurrent already consumed the event from the concurrent thread, just signal it so
                // FinishConcurrentCollect can wait for it again.
                SetEvent(this->concurrentWorkDoneEvent);

                EnsureNotCollecting();
            } else {
                Assert(UNREACHED);
            }

            Assert(collectionState == CollectionStateNotCollecting);
            Assert(this->isProcessingRescan == false);
        } else {
            // If we are shutting down and the wait for concurrent thread failed we fail fast
            // to avoid any use-after-free of the objects in the HeapAllocator's private heap.
            if (!restoreState) {
                AssertOrFailFastMsg(ret != WAIT_FAILED, "Wait for concurrent thread failed in AbortConcurrent.");
            }

            // Even if we weren't asked to restore states, we need to clean up the pending guest arena
            CleanupPendingUnroot();

            // Also need to release any pages held by the mark stack, if we abandoned it
            impl_->mark_context_.Abort();
        }
    }

    Assert(!this->hasPendingDeleteGuestArena);
    return ret == WAIT_OBJECT_0;
}

void Recycler::CleanupPendingUnroot() {
    Assert(!this->hasPendingConcurrentFindRoot);
    if (hasPendingUnpinnedObject) {
        impl_->pinned_object_map_.MapAndRemoveIf([](void *obj, PinRecord const &refCount) { return refCount == 0; });
        hasPendingUnpinnedObject = false;
    }

    if (hasPendingDeleteGuestArena) {
        DebugOnly(bool foundPendingDelete = false);
        DListBase<GuestArenaAllocator>::EditingIterator guestArenaIter(&impl_->guest_arena_list_);
        while (guestArenaIter.Next()) {
            GuestArenaAllocator &allocator = guestArenaIter.Data();
            if (allocator.pendingDelete) {
                allocator.SetLockBlockList(false);
                guestArenaIter.RemoveCurrent(&HeapAllocator::Instance);
                DebugOnly(foundPendingDelete = true);
            }
        }
        hasPendingDeleteGuestArena = false;
        Assert(foundPendingDelete);
    }
#if DBG
    else {
        DListBase<GuestArenaAllocator>::Iterator guestArenaIter(&impl_->guest_arena_list_);
        while (guestArenaIter.Next()) {
            GuestArenaAllocator &allocator = guestArenaIter.Data();
            Assert(!allocator.pendingDelete);
        }
    }
#endif
}

void Recycler::FinalizeConcurrent(bool restoreState) {
    bool needCleanExitState = restoreState;
#if defined(RECYCLER_DUMP_OBJECT_GRAPH)
    needCleanExitState = needCleanExitState || GetRecyclerFlagsTable().DumpObjectGraphOnExit;
#endif

    bool aborted = AbortConcurrent(needCleanExitState);
    SetCollectionState(CollectionStateExit);
    if (aborted && this->concurrentThread != NULL) {
        // In case the thread already died, wait for that too
        HANDLE handle[2] = {concurrentWorkDoneEvent, concurrentThread};

        SetEvent(concurrentWorkReadyEvent);

        SetThreadPriority(this->concurrentThread, THREAD_PRIORITY_NORMAL);
        // In case the thread already died, wait for that too
        uint32_t fRet = WaitForMultipleObjectsEx(2, handle, FALSE, INFINITE, FALSE);
        AssertOrFailFastMsg(fRet != WAIT_FAILED,
                            "Wait for concurrent thread failed. Check handles passed to WaitForMultipleObjectsEx.");
    }

    // Shutdown parallel threads and return the handle for them so the caller can
    // close it.
    parallelThread1.Shutdown();
    parallelThread2.Shutdown();

    if (concurrentIdleDecommitEvent != nullptr) {
        CloseHandle(concurrentIdleDecommitEvent);
        concurrentIdleDecommitEvent = nullptr;
    }

    CloseHandle(concurrentWorkDoneEvent);
    concurrentWorkDoneEvent = nullptr;

    if (concurrentWorkReadyEvent != NULL) {
        CloseHandle(concurrentWorkReadyEvent);
        concurrentWorkReadyEvent = nullptr;
    }

    if (needCleanExitState) {
        // We may do another marking pass to look for memory leaks;
        // Since we have shut down the concurrent thread, don't do a parallel mark.
        this->enableConcurrentMark = false;
        this->enableParallelMark = false;
        this->enableConcurrentSweep = false;
    }

    if (concurrentThread != NULL) {
        CloseHandle(concurrentThread);
        this->concurrentThread = nullptr;
    }
}

bool Recycler::EnableConcurrent(bool startAllThreads) {
    if (this->disableConcurrent) {
        return false;
    }

    if (!this->InitializeConcurrent()) {
        return false;
    }

    this->enableConcurrentMark = !CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ConcurrentMarkPhase);
    this->enableParallelMark = !CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ParallelMarkPhase);
    this->enableConcurrentSweep = !CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::ConcurrentSweepPhase);

    if (this->enableParallelMark && this->maxParallelism == 1) {
        // Disable parallel mark if only 1 CPU
        this->enableParallelMark = false;
    }

    {
        bool startConcurrentThread = true;
        bool startedParallelThread1 = false;
        bool startedParallelThread2 = false;

        if (startAllThreads) {
            if (this->enableParallelMark && this->maxParallelism > 2) {
                if (!parallelThread1.EnableConcurrent(true)) {
                    startConcurrentThread = false;
                } else {
                    startedParallelThread1 = true;
                    if (this->maxParallelism > 3) {
                        if (!parallelThread2.EnableConcurrent(true)) {
                            startConcurrentThread = false;
                        } else {
                            startedParallelThread2 = true;
                        }
                    }
                }
            }
        }

        if (startConcurrentThread) {
            auto concurrentThread = PlatformAgnostic::Thread::Create(
                &Recycler::StaticThreadProc, this, PlatformAgnostic::Thread::ThreadInitStackSizeParamIsAReservation,
                u"Chakra Background Recycler");

            if (concurrentThread != PlatformAgnostic::Thread::InvalidHandle) {
                HANDLE concurrentThreadWin32Handle = reinterpret_cast<HANDLE>(concurrentThread);
                // Wait for recycler thread to initialize
                HANDLE handle[2] = {this->concurrentWorkDoneEvent, concurrentThreadWin32Handle};
                uint32_t ret = WaitForMultipleObjectsEx(2, handle, FALSE, INFINITE, FALSE);
                if (ret == WAIT_OBJECT_0) {
                    this->concurrentThread = concurrentThreadWin32Handle;
                    return true;
                }

                CloseHandle(concurrentThreadWin32Handle);
            }
        }

        if (startedParallelThread1) {
            parallelThread1.Shutdown();
            if (startedParallelThread2) {
                parallelThread2.Shutdown();
            }
        }
    }

    // We failed to start a concurrent thread so we set these back to false and clean up
    this->enableConcurrentMark = false;
    this->enableParallelMark = false;
    this->enableConcurrentSweep = false;

    if (concurrentWorkReadyEvent) {
        CloseHandle(concurrentWorkReadyEvent);
        concurrentWorkReadyEvent = nullptr;
    }
    if (concurrentWorkDoneEvent) {
        CloseHandle(concurrentWorkDoneEvent);
        concurrentWorkDoneEvent = nullptr;
    }
    if (concurrentIdleDecommitEvent) {
        CloseHandle(concurrentIdleDecommitEvent);
        concurrentIdleDecommitEvent = nullptr;
    }

    return false;
}

void Recycler::ShutdownThread() {
    if (this->IsConcurrentEnabled()) {
        Assert(concurrentThread != NULL);

        FinalizeConcurrent(false);
    }
}

void Recycler::DisableConcurrent() {
    if (this->IsConcurrentEnabled()) {
        Assert(concurrentThread != NULL);

        FinalizeConcurrent(true);
        this->SetCollectionState(CollectionStateNotCollecting);
    }
}

bool Recycler::StartConcurrent(CollectionState const state) {
    // Reset the tick count to detect if the concurrent thread is taking too long
    tickCountStartConcurrent = GetTickCount();

    this->SetCollectionState(state);

    {
        Assert(concurrentThread != NULL);
        Assert(concurrentWorkReadyEvent != NULL);

        SetEvent(concurrentWorkReadyEvent);
        return true;
    }
}

BOOL Recycler::StartBackgroundMarkCollect() {
    auto span = chakra::Span::create("Recycler::StartBackgroundMarkCollect");
#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::ConcurrentMarkPhase);
#endif

    // Asynchronous concurrent mark
    BOOL success = StartAsynchronousBackgroundMark();

    return success;
}

BOOL Recycler::StartBackgroundMark(bool foregroundResetMark, bool foregroundFindRoots) {
    Assert(!this->CollectionInProgress());

    CollectionState backgroundState = CollectionStateConcurrentResetMarks;

    bool doBackgroundFindRoots = true;
    if (foregroundResetMark || foregroundFindRoots) {
        // In-thread synchronized GC on the concurrent thread
        ResetMarks(this->enableScanImplicitRoots ? ResetMarkFlags_SynchronizedImplicitRoots
                                                 : ResetMarkFlags_Synchronized);

        if (foregroundFindRoots) {
            this->SetCollectionState(CollectionStateFindRoots);
            FindRoots();
            ScanStack();
            Assert(collectionState == CollectionStateFindRoots);
            backgroundState = CollectionStateConcurrentMark;
            doBackgroundFindRoots = false;
        } else {
            // Do find roots in the background
            backgroundState = CollectionStateConcurrentFindRoots;
        }
    }

    if (doBackgroundFindRoots) {
        this->PrepareBackgroundFindRoots();
    }

    if (!StartConcurrent(backgroundState)) {
        if (doBackgroundFindRoots) {
            this->RevertPrepareBackgroundFindRoots();
        }
        this->collectionState = CollectionStateNotCollecting;
        return false;
    }

    return true;
}

BOOL Recycler::StartAsynchronousBackgroundMark() {
    // Debug flags to turn off background reset mark or background find roots, default to doing every concurrently
    return StartBackgroundMark(CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::BackgroundResetMarksPhase),
                               CUSTOM_PHASE_OFF1(GetRecyclerFlagsTable(), Js::BackgroundFindRootsPhase));
}

BOOL Recycler::StartSynchronousBackgroundMark() { return StartBackgroundMark(true, true); }

BOOL Recycler::StartConcurrentSweepCollect() {
    auto span = chakra::Span::create("Recycler::StartConcurrentSweepCollect");
    Assert(collectionState == CollectionStateNotCollecting);

#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::ConcurrentSweepPhase);
#endif
    this->Mark();

    // We don't have rescan data if we disabled concurrent mark, assume the worst
    // (which means it is harder to get into partial collect mode)
    bool needConcurrentSweep = this->Sweep(RecyclerSweepManager::MaxPartialCollectRescanRootBytes, true, true);
    FinishCollection(needConcurrentSweep);
    return true;
}

size_t Recycler::BackgroundRepeatMark() {
    Assert(this->backgroundRescanCount <= RecyclerHeuristic::MaxBackgroundRepeatMarkCount - 1);

    size_t rescannedPageCount = this->BackgroundRescan(RescanFlags_ResetWriteWatch);

    if (this->NeedOOMRescan() || this->isAborting) {
        // OOM'ed. Let's not continue
        return Recycler::InvalidScanRootBytes;
    }

    // Process mark stack
    this->DoBackgroundParallelMark();

    if (this->NeedOOMRescan()) {
        return Recycler::InvalidScanRootBytes;
    }

#ifdef RECYCLER_STATS
    Assert(this->backgroundRescanCount >= 1 &&
           this->backgroundRescanCount <= RecyclerHeuristic::MaxBackgroundRepeatMarkCount);
    this->collectionStats.backgroundMarkData[this->backgroundRescanCount - 1] = this->collectionStats.markData;
#endif

    return rescannedPageCount;
}

void Recycler::BackgroundMark() {
    Assert(this->DoQueueTrackedObject());
    this->backgroundRescanCount = 0;

    this->DoBackgroundParallelMark();

    if (this->NeedOOMRescan() || this->isAborting) {
        return;
    }

#ifdef RECYCLER_STATS
    this->collectionStats.backgroundMarkData[0] = this->collectionStats.markData;
#endif

    if (PHASE_OFF1(Js::BackgroundRepeatMarkPhase)) {
        return;
    }

    // We always do one repeat mark pass.
    size_t rescannedPageCount = this->BackgroundRepeatMark();

    if (this->NeedOOMRescan() || this->isAborting) {
        // OOM'ed. Let's not continue
        return;
    }

    Assert(rescannedPageCount != Recycler::InvalidScanRootBytes);

    // If we rescanned enough pages in the previous repeat mark pass, then do one more
    // to try to reduce the amount of work we need to do in-thread
    if (rescannedPageCount >= RecyclerHeuristic::BackgroundSecondRepeatMarkThreshold) {
        this->BackgroundRepeatMark();

        if (this->NeedOOMRescan() || this->isAborting) {
            // OOM'ed. Let's not continue
            return;
        }
    }
}

void Recycler::BackgroundMarkWeakRefs() {
    auto iterator = impl_->weak_reference_region_list_.GetIterator();
    while (iterator.Next()) {
        RecyclerWeakReferenceRegion region = iterator.Data();
        RecyclerWeakReferenceRegionItem<void *> *items = region.GetPtr();
        size_t count = region.GetCount();
        for (size_t index = 0; index < count; ++index) {
            RecyclerWeakReferenceRegionItem<void *> &item = items[index];
            if (item.ptr == nullptr) {
                continue;
            }

            if ((reinterpret_cast<uintptr_t>(item.heapBlock) & 0x1) == 0x1) {
                // This weak reference is already marked
                continue;
            }

            if (item.heapBlock == nullptr) {
                item.heapBlock = this->FindHeapBlock(item.ptr);
                if (item.heapBlock == nullptr) {
                    // This isn't a real weak reference, ignore it
                    continue;
                }
            }

            if (item.heapBlock->TestObjectMarkedBit(item.ptr)) {
                item.heapBlock = reinterpret_cast<HeapBlock *>(reinterpret_cast<uintptr_t>(item.heapBlock) | 0x1);
            }
        }
    }
}

void Recycler::BackgroundResetMarks() {
    Assert(IsMarkStackEmpty());
    this->scanPinnedObjectMap = true;
    this->hasScannedInitialImplicitRoots = false;

    impl_->heap_block_map_.ResetMarks();

    impl_->auto_heap_.ResetMarks(this->enableScanImplicitRoots ? ResetMarkFlags_InBackgroundThreadImplicitRoots
                                                      : ResetMarkFlags_InBackgroundThread);
}

void Recycler::PrepareBackgroundFindRoots() {
    Assert(!this->hasPendingConcurrentFindRoot);
    this->hasPendingConcurrentFindRoot = true;

    // Save the thread context here. The background thread
    // will use this saved context for the marking instead of
    // trying to get the live thread context of the thread
    SAVE_THREAD_CONTEXT();

    // Temporarily disable resize so the background can scan without
    // the memory being freed from under it
    impl_->pinned_object_map_.DisableResize();

    // Update the cached info for big blocks in the guest arena

    DListBase<GuestArenaAllocator>::EditingIterator guestArenaIter(&impl_->guest_arena_list_);
    while (guestArenaIter.Next()) {
        GuestArenaAllocator &allocator = guestArenaIter.Data();
        allocator.SetLockBlockList(true);

        if (allocator.pendingDelete) {
            Assert(this->hasPendingDeleteGuestArena);
            allocator.SetLockBlockList(false);
            guestArenaIter.RemoveCurrent(&HeapAllocator::Instance);
        } else if (this->backgroundFinishMarkCount == 0) {
            // Update the cached info for big block
            allocator.GetBigBlocks(false);
        }
    }
    this->hasPendingDeleteGuestArena = false;
}

void Recycler::RevertPrepareBackgroundFindRoots() {
    Assert(this->hasPendingConcurrentFindRoot);
    this->hasPendingConcurrentFindRoot = false;
    impl_->pinned_object_map_.EnableResize();
}

size_t Recycler::BackgroundFindRoots() {
#ifdef RECYCLER_STATS
    size_t lastMarkCount = this->collectionStats.markData.markCount;
#endif

    size_t scanRootBytes = 0;
    Assert(this->IsConcurrentFindRootState());
    Assert(this->hasPendingConcurrentFindRoot);
    Assert(this->inPartialCollectMode || this->DoQueueTrackedObject());

    // Only mark pinned object and guest arenas, which is where most of the roots are.
    // When we go back to the main thread to rescan, we will scan the rest of the root.

    // NOTE: purposefully not marking the transientPinnedObject there. as it is transient :)

    // background mark the pinned object. Since we are in concurrent find root state
    // the main thread won't delete any entries from the map, so concurrent read
    // to the map safe.

    scanRootBytes += this->ScanPinnedObjects</*background = */ true>();

    // background mark the guest arenas. Since we are in concurrent find root state
    // the main thread won't delete any arena, so concurrent reads to them are ok.
    DListBase<GuestArenaAllocator>::EditingIterator guestArenaIter(&impl_->guest_arena_list_);
    while (guestArenaIter.Next()) {
        GuestArenaAllocator &allocator = guestArenaIter.Data();
        if (allocator.pendingDelete) {
            // Skip guest arena that are already marked for delete
            Assert(this->hasPendingDeleteGuestArena);
            continue;
        }
        scanRootBytes += ScanArena(&allocator, true);
    }

    this->ScanImplicitRoots();

    this->hasPendingConcurrentFindRoot = false;
    this->SetCollectionState(CollectionStateConcurrentMark);

    RECYCLER_STATS_ADD(this, rootCount, this->collectionStats.markData.markCount - lastMarkCount);

    return scanRootBytes;
}

size_t Recycler::BackgroundFinishMark() {
    Assert(this->inPartialCollectMode || this->DoQueueTrackedObject());
    Assert(collectionState == CollectionStateConcurrentFinishMark);
    size_t rescannedRootBytes = FinishMarkRescan(true) * AutoSystemInfo::PageSize;
    this->SetCollectionState(CollectionStateConcurrentFindRoots);
    rescannedRootBytes += this->BackgroundFindRoots();
    this->SetCollectionState(CollectionStateConcurrentFinishMark);
    ProcessMark(true);
    return rescannedRootBytes;
}

void Recycler::SweepPendingObjects(RecyclerSweepManager &recyclerSweepManager) {
    impl_->auto_heap_.SweepPendingObjects(recyclerSweepManager);
}

void Recycler::ConcurrentTransferSweptObjects(RecyclerSweepManager &recyclerSweepManager) {
    Assert(!recyclerSweepManager.IsBackground());
    Assert((this->collectionState & Collection_TransferSwept) == Collection_TransferSwept);
    if (this->hasBackgroundFinishPartial) {
        this->hasBackgroundFinishPartial = false;
        this->ClearPartialCollect();
    }
    impl_->auto_heap_.ConcurrentTransferSweptObjects(recyclerSweepManager);
}

void Recycler::ConcurrentPartialTransferSweptObjects(RecyclerSweepManager &recyclerSweepManager) {
    Assert(!recyclerSweepManager.IsBackground());
    Assert(!this->hasBackgroundFinishPartial);
    impl_->auto_heap_.ConcurrentPartialTransferSweptObjects(recyclerSweepManager);
}

BOOL Recycler::FinishConcurrentCollectWrapped(CollectionFlags flags) {
    this->allowDispose = (flags & CollectOverride_AllowDispose) == CollectOverride_AllowDispose;
    this->skipStack = ((flags & CollectOverride_SkipStack) != 0);
    DebugOnly(this->isConcurrentGCOnIdle = (flags == CollectOnScriptIdle));
    BOOL collected =
        collectionWrapper->ExecuteRecyclerCollectionFunction(this, &Recycler::FinishConcurrentCollect, flags);
    return collected;
}

BOOL Recycler::WaitForConcurrentThread(uint32_t waitTime, RecyclerWaitReason caller) {
    Assert(this->IsConcurrentState() || this->collectionState == CollectionStateParallelMark);

    if (concurrentThread != NULL) {
        // Set the priority back to normal before we wait to ensure it doesn't starve
        SetThreadPriority(this->concurrentThread, THREAD_PRIORITY_NORMAL);
    }

    uint32_t ret = WaitForSingleObject(concurrentWorkDoneEvent, waitTime);

    if (concurrentThread != NULL) {
        if (ret == WAIT_TIMEOUT) {
            // Keep the priority boost.
            priorityBoost = true;
        } else {
            Assert(ret == WAIT_OBJECT_0);

            // Back to below normal
            SetThreadPriority(this->concurrentThread, THREAD_PRIORITY_BELOW_NORMAL);
            priorityBoost = false;
        }
    }

    return (ret == WAIT_OBJECT_0);
}

AutoProtectPages::AutoProtectPages(Recycler *recycler) : recycler(recycler) {}

BOOL Recycler::FinishConcurrentCollect(CollectionFlags flags) {
    if (!this->IsConcurrentState()) {
        Assert(false);
        return false;
    }

#ifdef PROFILE_EXEC
    [[maybe_unused]] Js::Phase concurrentPhase = Js::ConcurrentCollectPhase;
#endif
    // Don't do concurrent sweep if we have priority boosted.
    const BOOL forceInThread = flags & CollectOverride_ForceInThread;
    bool concurrent = (flags & CollectMode_Concurrent) != 0;
    concurrent = concurrent && (!priorityBoost || this->backgroundRescanCount != 1);
#ifdef RECYCLER_TRACE
    collectionParam.priorityBoostConcurrentSweepOverride = priorityBoost;
#endif

    const uint32_t waitTime =
        forceInThread ? INFINITE : RecyclerHeuristic::FinishConcurrentCollectWaitTime(this->GetRecyclerFlagsTable());
    const BOOL waited = WaitForConcurrentThread(waitTime, RecyclerWaitReason::FinishConcurrentCollect);
    if (!waited) {
        return false;
    }

    bool needConcurrentSweep = false;
    if (collectionState == CollectionStateRescanWait) {
#ifdef RECYCLER_TRACE
        PrintCollectTrace(this->inPartialCollectMode ? Js::ConcurrentPartialCollectPhase : Js::ConcurrentMarkPhase,
                          true);
#endif
        SetCollectionState(CollectionStateRescanFindRoots);

        // TODO: Change this behavior
        // ProtectPagesOnRescan is not supported in PageHeap mode because the page protection is changed
        // outside the PageAllocator in PageHeap mode and so pages are not in the state that the
        // PageAllocator expects when it goes to change the page protection
        // One viable fix is to move the guard page protection logic outside of the heap blocks
        // and into the page allocator
        AutoProtectPages protectPages{this};

        const bool backgroundFinishMark =
            !forceInThread && concurrent && ((flags & CollectOverride_BackgroundFinishMark) != 0);
        const uint32_t finishMarkWaitTime =
            RecyclerHeuristic::BackgroundFinishMarkWaitTime(backgroundFinishMark, GetRecyclerFlagsTable());
        size_t rescanRootBytes = FinishMark(finishMarkWaitTime);

        if (rescanRootBytes == Recycler::InvalidScanRootBytes) {
            Assert(this->IsMarkState());
            // we timeout trying to mark.
            return false;
        }

#ifdef RECYCLER_STATS
        collectionStats.continueCollectAllocBytes = impl_->auto_heap_.uncollectedAllocBytes;
#endif

        needConcurrentSweep = this->Sweep(rescanRootBytes, concurrent, true);
    } else {
        AssertMsg(this->collectionState == CollectionStateTransferSweptWait, "Do we need to handle this state?");
        FinishTransferSwept(flags);
    }

    FinishCollection(needConcurrentSweep);

    if (!this->CollectionInProgress()) {
        if (NeedExhaustiveRepeatCollect()) {
            DoCollect(static_cast<CollectionFlags>(flags & ~CollectMode_Partial));
        } else {
            EndCollection();
        }
    }

    return true;
}

void Recycler::FinishTransferSwept(CollectionFlags flags) {
    Assert(collectionState == CollectionStateTransferSweptWait);
#ifdef RECYCLER_TRACE
    PrintCollectTrace(Js::ConcurrentSweepPhase, true);
#endif
    SetCollectionState(CollectionStateTransferSwept);

    // We should have zeroed all the pages in the background thread
    Assert(!impl_->auto_heap_.HasZeroQueuedPages());
    impl_->auto_heap_.FlushBackgroundPages();

    Assert(this->recyclerSweepManager != nullptr);
    Assert(!this->recyclerSweepManager->IsBackground());
    if (this->inPartialCollectMode) {
        ConcurrentPartialTransferSweptObjects(*this->recyclerSweepManager);
    } else {
        ConcurrentTransferSweptObjects(*this->recyclerSweepManager);
    }
    recyclerSweepManager->EndSweep();
}

unsigned int Recycler::StaticThreadProc(void *lpParameter, void *threadHandle) {
    uint32_t ret = static_cast<uint32_t>(-1);
    Recycler *recycler = static_cast<Recycler *>(lpParameter);

#if DBG
    recycler->concurrentThreadExited = false;
#endif
    ret = recycler->ThreadProc();
    return ret;
}

void Recycler::StaticBackgroundWorkCallback(void *callbackData) {
    Recycler *recycler = static_cast<Recycler *>(callbackData);
    recycler->DoBackgroundWork(true);
}

void Recycler::DoBackgroundWork(bool forceForeground) {
    if (this->collectionState == CollectionStateConcurrentWrapperCallback) {
        this->collectionWrapper->ConcurrentCallback();
    } else if (this->collectionState == CollectionStateParallelMark) {
        this->ProcessParallelMark(false, &impl_->mark_context_);
    } else if (this->IsConcurrentMarkState()) {
        DebugOnly(impl_->mark_context_.GetPageAllocator()->SetConcurrentThreadId(::GetCurrentThreadId()));
        Assert(this->enableConcurrentMark);
        if (this->collectionState != CollectionStateConcurrentFinishMark) {
            this->StartQueueTrackedObject();
        }
        switch (this->collectionState) {
        case CollectionStateConcurrentResetMarks:
            this->BackgroundResetMarks();
            this->BackgroundResetWriteWatchAll();
            this->SetCollectionState(CollectionStateConcurrentFindRoots);
            // fall-through
        case CollectionStateConcurrentFindRoots:
            this->BackgroundFindRoots();
            this->SetCollectionState(CollectionStateConcurrentMark);
            // fall-through
        case CollectionStateConcurrentMark:
            this->BackgroundMark();
            this->collectionState = CollectionStateConcurrentMarkWeakRef;
            // fall-through
        case CollectionStateConcurrentMarkWeakRef:
            this->BackgroundMarkWeakRefs();
            Assert(this->collectionState == CollectionStateConcurrentMarkWeakRef);
            RECORD_TIMESTAMP(concurrentMarkFinishTime);
            break;
        case CollectionStateConcurrentFinishMark:
            this->backgroundRescanRootBytes = this->BackgroundFinishMark();
            Assert(!HasPendingMarkObjects());
            break;
        default:
            Assert(false);
            break;
        };

        this->SetCollectionState(CollectionStateRescanWait);
        DebugOnly(impl_->mark_context_.GetPageAllocator()->ClearConcurrentThreadId());
    } else {
        Assert(this->enableConcurrentSweep);

        {
            Assert(this->collectionState == CollectionStateConcurrentSweep);
        }

        {
            // Zero the queued pages first so they are available to be allocated
            impl_->auto_heap_.BackgroundZeroQueuedPages();
            Assert(this->recyclerSweepManager != nullptr);
            this->recyclerSweepManager->BackgroundSweep();

            // If allocations were allowed during concurrent sweep then the allocableHeapBlock lists still needs to be
            // swept so we will remain in CollectionStateConcurrentSweepPass1Wait state.
        }
        {

            // Drain the zero queue again as we might have free more during sweep
            // in the background
            impl_->auto_heap_.BackgroundZeroQueuedPages();

            Assert(this->collectionState == CollectionStateConcurrentSweep);
            this->SetCollectionState(CollectionStateTransferSweptWait);
        }
    }

    SetEvent(this->concurrentWorkDoneEvent);

    collectionWrapper->WaitCollectionCallBack();
}

uint32_t Recycler::ThreadProc() {
    Assert(this->IsConcurrentEnabled());

    // We do this before we set the concurrentWorkDoneEvent because GetModuleHandleEx requires
    // getting the loader lock. We could have the following case:
    //    Thread A => Initialize Concurrent Thread (C)
    //    C signals Signal Done
    //    C yields since its lower priority
    //    Thread A starts running- and is told to shut down.
    //    Thread A grabs loader lock as part of the shutdown sequence
    //    Thread A waits for C to be done
    //    C wakes up now- and tries to grab loader lock.
    // To prevent this deadlock, we call GetModuleHandleEx first and then set the concurrentWorkDoneEvent

    // Signal that the thread has started
    SetEvent(this->concurrentWorkDoneEvent);

    SetThreadPriority(::PAL_GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

#if defined(DBG) && defined(PROFILE_EXEC)
    impl_->background_profiler_page_allocator_.SetConcurrentThreadId(::GetCurrentThreadId());
#endif
    uint32_t handleCount = this->concurrentIdleDecommitEvent ? 2 : 1;
    HANDLE handles[2] = {this->concurrentWorkReadyEvent, this->concurrentIdleDecommitEvent};
    do {
        needIdleDecommitSignal = IdleDecommitSignal_None;

        uint32_t waitTime = impl_->auto_heap_.IdleDecommit();
        if (waitTime == INFINITE) {
            uint32_t ret = ::InterlockedCompareExchange(&needIdleDecommitSignal, IdleDecommitSignal_NeedSignal,
                                                        IdleDecommitSignal_None);
            if (ret == IdleDecommitSignal_NeedTimer) {
#if DBG
                if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::IdleDecommitPhase)) {
                    Output::Print(u"Recycler Thread IdleDecommit Need Timer\n");
                    Output::Flush();
                }
#endif
                continue;
            }
        }
#if DBG
        else {
            if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::IdleDecommitPhase)) {
                Output::Print(u"Recycler Thread IdleDecommit Wait %d\n", waitTime);
                Output::Flush();
            }
        }
#endif

        uint32_t result = WaitForMultipleObjectsEx(handleCount, handles, FALSE, waitTime, FALSE);

        if (result != WAIT_OBJECT_0) {
            Assert((handleCount == 2 && result == WAIT_OBJECT_0 + 1) ||
                   (waitTime != INFINITE && result == WAIT_TIMEOUT));
#if DBG
            if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::IdleDecommitPhase)) {
                if (result == WAIT_TIMEOUT) {
                    Output::Print(u"Recycler Thread IdleDecommit Timeout: %d\n", waitTime);
                } else {
                    Output::Print(u"Recycler Thread IdleDecommit Signaled\n");
                }
                Output::Flush();
            }
#endif
            continue;
        }
        if (this->collectionState == CollectionStateExit) {
#if DBG
            this->concurrentThreadExited = true;
#endif
            break;
        }

        DoBackgroundWork();
    } while (true);
    SetEvent(this->concurrentWorkDoneEvent);

    return 0;
}

void Recycler::FinishCollection(bool needConcurrentSweep) {
    Assert(!!this->InConcurrentSweep() == needConcurrentSweep);
    if (!needConcurrentSweep) {
        FinishCollection();
    } else {
        FinishDisposeObjects();
    }
}

void Recycler::FinishCollection() {
    Assert(!this->hasBackgroundFinishPartial);
    Assert(!this->hasPendingDeleteGuestArena);

    // Reset the time heuristics
    ScheduleNextCollection();

    {
        AutoSwitchCollectionStates collectionState(this,
                                                   /* entry  state */ CollectionStatePostCollectionCallback,
                                                   /* exit   state */ CollectionStateNotCollecting);

        collectionWrapper->PostCollectionCallBack();
    }

    this->backgroundFinishMarkCount = 0;

    // Do a partial page decommit now
    if (decommitOnFinish) {
        impl_->auto_heap_.DecommitNow(false);
        this->decommitOnFinish = false;
    }

    RECYCLER_SLOW_CHECK(impl_->auto_heap_.Check());

#ifdef RECYCLER_MEMORY_VERIFY
    this->Verify(Js::RecyclerPhase);
#endif
#ifdef RECYCLER_FINALIZE_CHECK
    this->VerifyFinalize();
#endif

    FinishDisposeObjects();

#ifdef RECYCLER_FINALIZE_CHECK
    if (!this->IsMarkState()) {
        this->VerifyFinalize();
    }
#endif

    RECORD_TIMESTAMP(currentCollectionEndTime);
}

void Recycler::SetCollectionWrapper(RecyclerCollectionWrapper *wrapper) {
    this->collectionWrapper = wrapper;
    this->Cookie = wrapper->GetRandomNumber();
}

size_t Recycler::GetAlignedSize(size_t size) { return HeapInfo::GetAlignedSize(size); }

HeapInfo *Recycler::GetDefaultHeapInfo() { return impl_->auto_heap_.GetDefaultHeap(); }

// TODO: (leish) remove following function? seems not make sense to re-allocate in recycler
char *Recycler::Realloc(void *buffer, size_t existingBytes, size_t requestedBytes, bool truncate) {
    Assert(requestedBytes > 0);

    if (existingBytes == 0) {
        Assert(buffer == nullptr);
        return Alloc(requestedBytes);
    }

    Assert(buffer != nullptr);

    size_t nbytes = AllocSizeMath::Align(requestedBytes, HeapConstants::ObjectGranularity);

    // Since we successfully allocated, we shouldn't have integer overflow here
    size_t nbytesExisting = AllocSizeMath::Align(existingBytes, HeapConstants::ObjectGranularity);
    Assert(nbytesExisting >= existingBytes);

    if (nbytes == nbytesExisting) {
        return static_cast<char *>(buffer);
    }

    char *replacementBuf = this->Alloc(requestedBytes);
    if (replacementBuf != nullptr) {
        // Truncate
        if (existingBytes > requestedBytes && truncate) {
            js_memcpy_s(replacementBuf, requestedBytes, buffer, requestedBytes);
        } else {
            js_memcpy_s(replacementBuf, requestedBytes, buffer, existingBytes);
        }
    }

    if (nbytesExisting > 0) {
        this->Free(buffer, nbytesExisting);
    }

    return replacementBuf;
}

uint Recycler::GetPinnedObjectCount() const { return impl_->pinned_object_map_.Count(); }

bool Recycler::ForceSweepObject() {
#if DBG
    // Force sweeping the object so we can assert that we are not sweeping objects that are still implicit roots
    if (this->enableScanImplicitRoots) {
        return true;
    }
#endif
    return false;
}

bool Recycler::ShouldIdleCollectOnExit() {
    // Always reset partial heuristics even if we are not doing idle collecting
    // So we don't carry the heuristics to the next script activation
    this->ResetPartialHeuristicCounters();

    if (this->CollectionInProgress()) {

        // Don't schedule an idle collect if there is a collection going on already
        // IDLE-GC-TODO: Fix ResetHeuristics in the GC so we can detect memory allocation during
        // the concurrent collect and still schedule an idle collect
        return false;
    }

    if (CUSTOM_PHASE_FORCE1(GetRecyclerFlagsTable(), Js::IdleCollectPhase)) {
        return true;
    }

    uint32_t nextTime = tickCountNextCollection - tickDiffToNextCollect;
    // We will try to start a concurrent collect if we are within .9 ms to next scheduled collection, AND,
    // the size of allocation is larger than 32M. This is similar to CollectionAllocation logic, just
    // earlier in both time heuristic and size heuristic, so we can do some concurrent GC while we are
    // not in script.
    if (impl_->auto_heap_.uncollectedAllocBytes >= RecyclerHeuristic::Instance.MaxUncollectedAllocBytesOnExit &&
        GetTickCount() > nextTime) {
#ifdef RECYCLER_TRACE
        if (CUSTOM_PHASE_TRACE1(GetRecyclerFlagsTable(), Js::IdleCollectPhase)) {
            if (impl_->auto_heap_.uncollectedAllocBytes >= RecyclerHeuristic::Instance.MaxUncollectedAllocBytesOnExit) {
                Output::Print(u"%04X> Idle collect on exit: alloc %d\n", ::GetCurrentThreadId(),
                              impl_->auto_heap_.uncollectedAllocBytes);
            } else {
                Output::Print(u"%04X> Idle collect on exit: time %d\n", ::GetCurrentThreadId(),
                              tickCountNextCollection - GetTickCount());
            }
            Output::Flush();
        }
#endif

        this->CollectNow<CollectNowConcurrent>();
        return false;
    }

    Assert(!this->CollectionInProgress());
    // Idle GC use the size heuristic. Only need to schedule on if we passed it.
    return (impl_->auto_heap_.uncollectedAllocBytes >= RecyclerHeuristic::IdleUncollectedAllocBytesCollection);
}

bool RecyclerParallelThread::StartConcurrent() {
    {
        // This may be the first time.  If so, initialize and create thread.
        if (this->concurrentWorkDoneEvent == NULL) {
            return this->EnableConcurrent(false);
        } else {
            Assert(this->concurrentThread != NULL);
            Assert(this->concurrentWorkReadyEvent != NULL);

            // signal that thread has been initialized
            SetEvent(this->concurrentWorkReadyEvent);
        }
    }
    return true;
}

bool RecyclerParallelThread::EnableConcurrent(bool waitForThread) {
    this->synchronizeOnStartup = waitForThread;

    Assert(this->concurrentWorkDoneEvent == NULL);
    Assert(this->concurrentWorkReadyEvent == NULL);
    Assert(this->concurrentThread == NULL);

    this->concurrentWorkDoneEvent = CreateEventW(FALSE, FALSE);
    if (this->concurrentWorkDoneEvent == nullptr) {
        return false;
    }

    this->concurrentWorkReadyEvent = CreateEventW(FALSE, FALSE);
    if (this->concurrentWorkReadyEvent == nullptr) {
        CloseHandle(this->concurrentWorkDoneEvent);
        this->concurrentWorkDoneEvent = NULL;
        return false;
    }

    auto threadHandle = PlatformAgnostic::Thread::Create(
        &RecyclerParallelThread::StaticThreadProc, this,
        PlatformAgnostic::Thread::ThreadInitStackSizeParamIsAReservation, u"Chakra Recycler Parallel Thread");

    if (threadHandle != PlatformAgnostic::Thread::InvalidHandle) {
        this->concurrentThread = reinterpret_cast<HANDLE>(threadHandle);
    }

    if (this->concurrentThread != nullptr && waitForThread) {
        // Wait for thread to initialize
        HANDLE handle[2] = {this->concurrentWorkDoneEvent, this->concurrentThread};
        uint32_t ret = WaitForMultipleObjectsEx(2, handle, FALSE, INFINITE, FALSE);
        if (ret == WAIT_OBJECT_0) {
            return true;
        }

        CloseHandle(concurrentThread);
        concurrentThread = nullptr;
    }

    if (this->concurrentThread == nullptr) {
        CloseHandle(this->concurrentWorkDoneEvent);
        this->concurrentWorkDoneEvent = NULL;
        CloseHandle(this->concurrentWorkReadyEvent);
        this->concurrentWorkReadyEvent = NULL;
        return false;
    }

    return true;
}

template <uint parallelId>
void Recycler::ParallelWorkFunc() {
    Assert(parallelId == 0 || parallelId == 1);

    MarkContext *markContext = (parallelId == 0 ? &impl_->parallel_mark_context2_ : &impl_->parallel_mark_context3_);

    switch (this->collectionState) {
    case CollectionStateParallelMark:
        this->ProcessParallelMark(false, markContext);
        break;

    case CollectionStateBackgroundParallelMark:
        this->ProcessParallelMark(true, markContext);
        break;

    default:
        Assert(false);
    }
}

void RecyclerParallelThread::WaitForConcurrent() {
    Assert(this->concurrentThread != NULL);
    Assert(this->concurrentWorkDoneEvent != NULL);

    [[maybe_unused]] uint32_t ret = WaitForSingleObject(concurrentWorkDoneEvent, INFINITE);
    Assert(ret == WAIT_OBJECT_0);
}

void RecyclerParallelThread::Shutdown() {
    Assert(this->recycler->collectionState == CollectionStateExit);

    {
        if (this->concurrentThread != NULL) {
            HANDLE handles[2] = {concurrentWorkDoneEvent, concurrentThread};

            SetEvent(concurrentWorkReadyEvent);

            // During process shutdown, OS might kill this (recycler parallel i.e. concurrent) thread and it will not
            // get chance to signal concurrentWorkDoneEvent. When we are performing shutdown of main (recycler) thread
            // here, if we wait on concurrentWorkDoneEvent, WaitForObject() will never return. Hence wait for
            // concurrentWorkDoneEvent + concurrentThread so if concurrentThread got killed, WaitForObject() will return
            // and we will proceed further.
            [[maybe_unused]] uint32_t fRet = WaitForMultipleObjectsEx(2, handles, FALSE, INFINITE, FALSE);
            AssertMsg(fRet != WAIT_FAILED, "Check handles passed to WaitForMultipleObjectsEx.");

            CloseHandle(this->concurrentWorkDoneEvent);
            this->concurrentWorkDoneEvent = NULL;
            CloseHandle(this->concurrentWorkReadyEvent);
            this->concurrentWorkReadyEvent = NULL;
            CloseHandle(this->concurrentThread);
            this->concurrentThread = NULL;
        }
    }

    Assert(this->concurrentThread == NULL);
    Assert(this->concurrentWorkReadyEvent == NULL);
    Assert(this->concurrentWorkDoneEvent == NULL);
}

// static
unsigned int RecyclerParallelThread::StaticThreadProc(void *lpParameter, void *threadHandle) {
    uint32_t ret = static_cast<uint32_t>(-1);
    RecyclerParallelThread *parallelThread = static_cast<RecyclerParallelThread *>(lpParameter);
    Recycler *recycler = parallelThread->recycler;
    RecyclerParallelThread::WorkFunc workFunc = parallelThread->workFunc;

    Assert(recycler->IsConcurrentEnabled());

    // If this thread is created on demand we already have work to process and do not need to wait
    bool mustWait = parallelThread->synchronizeOnStartup;

    do {
        if (mustWait) {
            // Signal completion and wait for next work
            SetEvent(parallelThread->concurrentWorkDoneEvent);
            [[maybe_unused]] uint32_t result = WaitForSingleObject(parallelThread->concurrentWorkReadyEvent, INFINITE);
            Assert(result == WAIT_OBJECT_0);
        }

        if (recycler->collectionState == CollectionStateExit) {
            // Exit thread
            break;
        }

        // Invoke the workFunc to do real work
        (recycler->*workFunc)();

        // We always wait after the first time
        mustWait = true;
    } while (true);

    // Signal to main thread that we have stopped processing and will shut down.
    // Note that after this point, we cannot access anything on the Recycler instance
    // because the main thread may have torn it down already.
    SetEvent(parallelThread->concurrentWorkDoneEvent);

    ret = 0;
    return ret;
}

// static
void RecyclerParallelThread::StaticBackgroundWorkCallback(void *callbackData) {
    RecyclerParallelThread *parallelThread = static_cast<RecyclerParallelThread *>(callbackData);
    Recycler *recycler = parallelThread->recycler;
    RecyclerParallelThread::WorkFunc workFunc = parallelThread->workFunc;

    (recycler->*workFunc)();

    SetEvent(parallelThread->concurrentWorkDoneEvent);
}

#ifdef RECYCLER_TRACE
void Recycler::CaptureCollectionParam(CollectionFlags flags, bool repeat) {
    collectionParam.priorityBoostConcurrentSweepOverride = false;
    collectionParam.repeat = repeat;
    collectionParam.finishOnly = false;
    collectionParam.flags = flags;
    collectionParam.uncollectedAllocBytes = impl_->auto_heap_.uncollectedAllocBytes;
    collectionParam.uncollectedNewPageCountPartialCollect = this->uncollectedNewPageCountPartialCollect;
    collectionParam.inPartialCollectMode = inPartialCollectMode;
    collectionParam.uncollectedNewPageCount = impl_->auto_heap_.uncollectedNewPageCount;
    collectionParam.unusedPartialCollectFreeBytes = impl_->auto_heap_.unusedPartialCollectFreeBytes;
}

void Recycler::PrintCollectTrace(Js::Phase phase, bool finish, bool noConcurrentWork) {
    if (GetRecyclerFlagsTable().Trace.IsEnabled(Js::RecyclerPhase) || GetRecyclerFlagsTable().Trace.IsEnabled(phase)) {
        const BOOL allocSize = collectionParam.flags & CollectHeuristic_AllocSize;
        const BOOL timedIfScriptActive = collectionParam.flags & CollectHeuristic_TimeIfScriptActive;
        const BOOL timedIfInScript = collectionParam.flags & CollectHeuristic_TimeIfInScript;
        const BOOL timed = (timedIfScriptActive && isScriptActive) || (timedIfInScript && isInScript) ||
            (collectionParam.flags & CollectHeuristic_Time);
        const BOOL concurrent = collectionParam.flags & CollectMode_Concurrent;
        const BOOL finishConcurrent = collectionParam.flags & CollectOverride_FinishConcurrent;
        const BOOL exhaustive = collectionParam.flags & CollectMode_Exhaustive;
        const BOOL forceInThread = collectionParam.flags & CollectOverride_ForceInThread;
        const BOOL forceFinish = collectionParam.flags & CollectOverride_ForceFinish;

        BOOL partial = collectionParam.flags & CollectMode_Partial;

        Output::Print(u"%04X> RC(%p): %s%s%s%s%s%s%s:", this->mainThreadId, this,
                      collectionParam.domCollect ? u"[DOM] " : u"", collectionParam.repeat ? u"[Repeat] " : u"",
                      this->inDispose ? u"[Nested]" : u"", forceInThread ? u"Force In thread " : u"",
                      finish ? u"Finish " : u"", exhaustive ? u"Exhaustive " : u"", Js::PhaseNames[phase]);

        if (noConcurrentWork) {
            Assert(finish);
            Output::Print(u" No concurrent work");
        } else if (collectionParam.finishOnly) {
            Assert(!collectionParam.repeat);
            Assert(finish);
            if (collectionState == CollectionStateRescanWait) {
                if (forceFinish) {
                    Output::Print(u" Force finish mark and sweep");
                } else if (concurrent && this->enableConcurrentSweep) {
                    if (!collectionParam.priorityBoostConcurrentSweepOverride) {
                        Output::Print(u" Finish mark and start concurrent sweep");
                    } else {
                        Output::Print(u" Finish mark and sweep (priority boost overridden concurrent sweep)");
                    }
                } else {
                    Output::Print(u" Finish mark and sweep");
                }
            } else {
                Assert(collectionState == CollectionStateTransferSweptWait);
                if (forceFinish) {
                    Output::Print(u" Force finish sweep");
                } else {
                    Output::Print(u" Finish sweep");
                }
            }
        } else {
            if (finish && !concurrent) {
                Output::Print(u" Not concurrent collect");
            }
            if ((finish && finishConcurrent)) {
                Output::Print(u" No heuristic");
            } else if (finish && priorityBoost) {
                Output::Print(u" Priority boost no heuristic");
            } else {
                Output::SkipToColumn(50);
                bool byteCountUsed = false;
                bool timeUsed = false;

                bool newPageUsed = false;
                if (phase == Js::PartialCollectPhase || phase == Js::ConcurrentPartialCollectPhase) {
                    Assert(collectionParam.flags & CollectMode_Partial);
                    newPageUsed = !!allocSize;
                } else if (partial && collectionParam.inPartialCollectMode &&
                           collectionParam.uncollectedNewPageCount >
                               collectionParam.uncollectedNewPageCountPartialCollect) {
                    newPageUsed = true;
                } else {
                    byteCountUsed = !!allocSize;
                    timeUsed = !!timed;
                }

                Output::Print(byteCountUsed ? u"*" : (allocSize ? u" " : u"~"));
                Output::Print(u"B:%8d ", collectionParam.uncollectedAllocBytes);
                Output::Print(timeUsed ? u"*" : (timed ? u" " : u"~"));
                Output::Print(u"T:%4d ", -collectionParam.timeDiff);
                if (collectionParam.inPartialCollectMode) {
                    Output::Print(u"L:%5d ", collectionParam.uncollectedNewPageCountPartialCollect);
                } else {
                    Output::Print(u"L:----- ");
                }
                Output::Print(newPageUsed ? u"*" : (partial ? u" " : u"~"));
                Output::Print(u"P:%5d(%9d) ", collectionParam.uncollectedNewPageCount,
                              collectionParam.uncollectedNewPageCount * AutoSystemInfo::PageSize);
                Output::Print(u"U:%8d", collectionParam.unusedPartialCollectFreeBytes);
            }
        }
        Output::Print(u"\n");
        Output::Flush();
    }
}
#endif

ArenaAllocator *Recycler::GetClientTrackedMemoryAllocator() const { return &impl_->client_tracked_object_allocator_; }

HeapInfo *Recycler::GetHeapInfo() { return this->impl_->auto_heap_.GetDefaultHeap(); }

HeapInfoManager &Recycler::GetAutoHeap() { return impl_->auto_heap_; }

#ifdef RECYCLER_STATS
void Recycler::PrintHeapBlockStats(char16_t const *name, HeapBlock::HeapBlockType type) {
    size_t liveCount = collectionStats.heapBlockCount[type] - collectionStats.heapBlockFreeCount[type];

    Output::Print(u" %6s : %5d %5d %5d %5.1f", name, liveCount, collectionStats.heapBlockFreeCount[type],
                  collectionStats.heapBlockCount[type],
                  static_cast<double>(collectionStats.heapBlockFreeCount[type]) /
                      static_cast<double>(collectionStats.heapBlockCount[type]) * 100);

    if (type < HeapBlock::SmallBlockTypeCount) {
        Output::Print(u" : %5d %6.1f : %5d %6.1f", collectionStats.heapBlockSweptCount[type],
                      static_cast<double>(collectionStats.heapBlockSweptCount[type]) / static_cast<double>(liveCount) *
                          100,
                      collectionStats.heapBlockConcurrentSweptCount[type],
                      static_cast<double>(collectionStats.heapBlockConcurrentSweptCount[type]) /
                          static_cast<double>(collectionStats.heapBlockSweptCount[type]) * 100);
    }
}

void Recycler::PrintHeapBlockMemoryStats(char16_t const *name, HeapBlock::HeapBlockType type) {
    size_t allocableFreeByteCount = collectionStats.heapBlockFreeByteCount[type];
    size_t partialUnusedBytes = 0;
    if (this->enablePartialCollect) {
        partialUnusedBytes = allocableFreeByteCount - collectionStats.smallNonLeafHeapBlockPartialReuseBytes[type];
        allocableFreeByteCount -= partialUnusedBytes;
    }
    size_t blockPages = type < HeapBlock::HeapBlockType::SmallAllocBlockTypeCount
        ? SmallAllocationBlockAttributes::PageCount
        : MediumAllocationBlockAttributes::PageCount;
    size_t totalByteCount = (collectionStats.heapBlockCount[type] - collectionStats.heapBlockFreeCount[type]) *
        blockPages * AutoSystemInfo::PageSize;
    size_t liveByteCount = totalByteCount - collectionStats.heapBlockFreeByteCount[type];
    Output::Print(u" %6s: %10d %10d", name, liveByteCount, allocableFreeByteCount);

    if (this->enablePartialCollect &&
        (type == HeapBlock::HeapBlockType::SmallNormalBlockType ||
         type == HeapBlock::HeapBlockType::SmallFinalizableBlockType ||
         type == HeapBlock::HeapBlockType::SmallNormalBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::SmallFinalizableBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::MediumNormalBlockType ||
         type == HeapBlock::HeapBlockType::MediumFinalizableBlockType ||
         type == HeapBlock::HeapBlockType::MediumNormalBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::MediumFinalizableBlockWithBarrierType)) {
        Output::Print(u" %10d", partialUnusedBytes);
    } else {
        Output::Print(u"           ");
    }

    Output::Print(u" %10d %6.1f", totalByteCount,
                  static_cast<double>(allocableFreeByteCount) / static_cast<double>(totalByteCount) * 100);

    if (this->enablePartialCollect &&
        (type == HeapBlock::HeapBlockType::SmallNormalBlockType ||
         type == HeapBlock::HeapBlockType::SmallFinalizableBlockType ||
         type == HeapBlock::HeapBlockType::SmallNormalBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::SmallFinalizableBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::MediumNormalBlockType ||
         type == HeapBlock::HeapBlockType::MediumFinalizableBlockType ||
         type == HeapBlock::HeapBlockType::MediumNormalBlockWithBarrierType ||
         type == HeapBlock::HeapBlockType::MediumFinalizableBlockWithBarrierType)) {
        Output::Print(u" %6.1f", static_cast<double>(partialUnusedBytes) / static_cast<double>(totalByteCount) * 100);
    }
}

void Recycler::PrintHeuristicCollectionStats() {
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"GC Trigger   : %10s %10s %10s", u"Start", u"Continue", u"Finish");
    if (this->enablePartialCollect) {
        Output::Print(u" | Heuristics                   : %10s %10s %5s", u"", u"", u"%");
    }
    Output::Print(u"\n");

    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u" Alloc bytes : %10d %10d %10d", collectionStats.startCollectAllocBytes,
                  collectionStats.continueCollectAllocBytes, this->impl_->auto_heap_.uncollectedAllocBytes);
    if (this->enablePartialCollect) {
        Output::Print(u" | Cost                         : %10d %10d %5.1f", collectionStats.rescanRootBytes,
                      collectionStats.estimatedPartialReuseBytes, collectionStats.collectCost * 100);
    }
    Output::Print(u"\n");

    if (this->enablePartialCollect) {
        Output::Print(
            u"                                                | Efficacy                     : %10s %10s %5.1f\n", u"",
            u"", collectionStats.collectEfficacy * 100);
    }

    if (this->enablePartialCollect) {
        Output::Print(u" New page    : %10d %10s %10d", collectionStats.startCollectNewPageCount, u"",
                      impl_->auto_heap_.uncollectedNewPageCount);
        Output::Print(u" | Partial Uncollect New Page   : %10d %10d",
                      collectionStats.uncollectedNewPageCountPartialCollect * AutoSystemInfo::PageSize,
                      this->uncollectedNewPageCountPartialCollect * AutoSystemInfo::PageSize);
        Output::Print(u"\n");
    }

    Output::Print(u" Finish try  : %10d %10s %10s", collectionStats.finishCollectTryCount, u"", u"");
    if (this->enablePartialCollect) {
        Output::Print(u" | Partial Reuse Min Free Bytes :            %10d",
                      collectionStats.partialCollectSmallHeapBlockReuseMinFreeBytes * AutoSystemInfo::PageSize);
    }
    Output::Print(u"\n");
}

void Recycler::PrintMarkCollectionStats() {
    size_t nonMark = collectionStats.tryMarkCount + collectionStats.tryMarkInteriorCount - collectionStats.remarkCount -
        collectionStats.markData.markCount;
    size_t invalidCount = nonMark - collectionStats.tryMarkNullCount - collectionStats.tryMarkUnalignedCount -
        collectionStats.tryMarkNonRecyclerMemoryCount - collectionStats.tryMarkInteriorNonRecyclerMemoryCount -
        collectionStats.tryMarkInteriorNullCount;
    size_t leafCount = collectionStats.markData.markCount - collectionStats.scanCount;
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"Try Mark    :%9s %5s %10s | Non-Mark  : %9s %5s | Mark    :%9s %5s \n", u"Count", u"%", u"Bytes",
                  u"Count", u"%", u"Count", u"%");
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(
        u" TryMark    :%9d       %10d | Null      : %9d %5.1f | Scan    :%9d %5.1f\n", collectionStats.tryMarkCount,
        collectionStats.tryMarkCount * sizeof(void *), collectionStats.tryMarkNullCount,
        static_cast<double>(collectionStats.tryMarkNullCount) / static_cast<double>(nonMark) * 100,
        collectionStats.scanCount,
        static_cast<double>(collectionStats.scanCount) / static_cast<double>(collectionStats.markData.markCount) * 100);
    Output::Print(u"   Non-Mark :%9d %5.1f            | Unaligned : %9d %5.1f | Leaf    :%9d %5.1f\n", nonMark,
                  static_cast<double>(nonMark) / static_cast<double>(collectionStats.tryMarkCount) * 100,
                  collectionStats.tryMarkUnalignedCount,
                  static_cast<double>(collectionStats.tryMarkUnalignedCount) / static_cast<double>(nonMark) * 100,
                  leafCount,
                  static_cast<double>(leafCount) / static_cast<double>(collectionStats.markData.markCount) * 100);
    Output::Print(
        u"   Mark     :%9d %5.1f %10d | Non GC    : %9d %5.1f | Track   :%9d\n", collectionStats.markData.markCount,
        static_cast<double>(collectionStats.markData.markCount) / static_cast<double>(collectionStats.tryMarkCount) *
            100,
        collectionStats.markData.markBytes, collectionStats.tryMarkNonRecyclerMemoryCount,
        static_cast<double>(collectionStats.tryMarkNonRecyclerMemoryCount) / static_cast<double>(nonMark) * 100,
        collectionStats.trackCount);
    Output::Print(u"   Remark   :%9d %5.1f            | Invalid   : %9d %5.1f \n", collectionStats.remarkCount,
                  static_cast<double>(collectionStats.remarkCount) / static_cast<double>(collectionStats.tryMarkCount) *
                      100,
                  invalidCount, static_cast<double>(invalidCount) / static_cast<double>(nonMark) * 100);
    Output::Print(u" TryMark Int:%9d       %10d | Null Int  : %9d %5.1f | Root    :%9d | New     :%9d\n",
                  collectionStats.tryMarkInteriorCount, collectionStats.tryMarkInteriorCount * sizeof(void *),
                  collectionStats.tryMarkInteriorNullCount,
                  static_cast<double>(collectionStats.tryMarkInteriorNullCount) / static_cast<double>(nonMark) * 100,
                  collectionStats.rootCount, collectionStats.markThruNewObjCount);
    Output::Print(u"                                        | Non GC Int: %9d %5.1f | Stack   :%9d | NewFalse:%9d\n",
                  collectionStats.tryMarkInteriorNonRecyclerMemoryCount,
                  static_cast<double>(collectionStats.tryMarkInteriorNonRecyclerMemoryCount) /
                      static_cast<double>(nonMark) * 100,
                  collectionStats.stackCount, collectionStats.markThruFalseNewObjCount);
}

void Recycler::PrintBackgroundCollectionStat(RecyclerCollectionStats::MarkData const &markData) {
    Output::Print(u"BgSmall : %5d %6d %10d | BgLarge : %5d %6d %10d | BgMark :%9d ", markData.rescanPageCount,
                  markData.rescanObjectCount, markData.rescanObjectByteCount, markData.rescanLargePageCount,
                  markData.rescanLargeObjectCount, markData.rescanLargeByteCount, markData.markCount);
    double markRatio =
        static_cast<double>(markData.markCount) / static_cast<double>(collectionStats.markData.markCount) * 100;
    if (markRatio == 100.0) {
        Output::Print(u" 100");
    } else {
        Output::Print(u"%4.1f", markRatio);
    }
    Output::Print(u"\n");
}

void Recycler::PrintBackgroundCollectionStats() {
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"BgSmall : %5s %6s %10s | BgLarge : %5s %6s %10s | BgMark :%9s %4s %s\n", u"Pages", u"Count",
                  u"Bytes", u"Pages", u"Count", u"Bytes", u"Count", u"%", u"NonLeafBytes   %");
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");

    this->PrintBackgroundCollectionStat(collectionStats.backgroundMarkData[0]);
    for (uint repeatCount = 1; repeatCount < RecyclerHeuristic::MaxBackgroundRepeatMarkCount; repeatCount++) {
        if (collectionStats.backgroundMarkData[repeatCount].markCount == 0) {
            break;
        }
        collectionStats.backgroundMarkData[repeatCount].rescanPageCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanPageCount;
        collectionStats.backgroundMarkData[repeatCount].rescanObjectCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanObjectCount;
        collectionStats.backgroundMarkData[repeatCount].rescanObjectByteCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanObjectByteCount;
        collectionStats.backgroundMarkData[repeatCount].rescanLargePageCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanLargePageCount;
        collectionStats.backgroundMarkData[repeatCount].rescanLargeObjectCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanLargeObjectCount;
        collectionStats.backgroundMarkData[repeatCount].rescanLargeByteCount -=
            collectionStats.backgroundMarkData[repeatCount - 1].rescanLargeByteCount;
        this->PrintBackgroundCollectionStat(collectionStats.backgroundMarkData[repeatCount]);
    }
}

void Recycler::PrintMemoryStats() {
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"-------------\n");
    Output::Print(u"Memory (Bytes) %4s %10s %10s %10s %6s %6s\n", u"Live", u"Free", u"Unused", u"Total", u"Free%",
                  u"Unused%");
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"-------------\n");

    PrintHeapBlockMemoryStats(u"Small", HeapBlock::SmallNormalBlockType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"SmFin", HeapBlock::SmallFinalizableBlockType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"SmSWB", HeapBlock::SmallNormalBlockWithBarrierType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"SmFinSWB", HeapBlock::SmallFinalizableBlockWithBarrierType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"SmLeaf", HeapBlock::SmallLeafBlockType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"Medium", HeapBlock::MediumNormalBlockType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"MdFin", HeapBlock::MediumFinalizableBlockType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"MdSWB", HeapBlock::MediumNormalBlockWithBarrierType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"MdFinSWB", HeapBlock::MediumFinalizableBlockWithBarrierType);
    Output::Print(u"\n");
    PrintHeapBlockMemoryStats(u"MdLeaf", HeapBlock::MediumLeafBlockType);
    Output::Print(u"\n");

    size_t largeHeapBlockUnusedByteCount = collectionStats.largeHeapBlockTotalByteCount -
        collectionStats.largeHeapBlockUsedByteCount - collectionStats.heapBlockFreeByteCount[HeapBlock::LargeBlockType];
    Output::Print(u"  Large: %10d %10d %10d %10d %6.1f %6.1f\n", collectionStats.largeHeapBlockUsedByteCount,
                  collectionStats.heapBlockFreeByteCount[HeapBlock::LargeBlockType], largeHeapBlockUnusedByteCount,
                  collectionStats.largeHeapBlockTotalByteCount,
                  static_cast<double>(collectionStats.heapBlockFreeByteCount[HeapBlock::LargeBlockType]) /
                      static_cast<double>(collectionStats.largeHeapBlockTotalByteCount) * 100,
                  static_cast<double>(largeHeapBlockUnusedByteCount) /
                      static_cast<double>(collectionStats.largeHeapBlockTotalByteCount) * 100);

    Output::Print(u"\nSmall heap block zeroing stats since last GC\n");
    Output::Print(
        u"Number of blocks with sweep state empty: normal=%d finalizable=%d leaf=%d\nNumber of blocks zeroed: %d\n",
        collectionStats.numEmptySmallBlocks[HeapBlock::SmallNormalBlockType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::SmallNormalBlockWithBarrierType],
        collectionStats.numEmptySmallBlocks[HeapBlock::SmallFinalizableBlockType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::SmallFinalizableBlockWithBarrierType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::MediumNormalBlockType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::MediumNormalBlockWithBarrierType],
        collectionStats.numEmptySmallBlocks[HeapBlock::MediumFinalizableBlockType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::MediumFinalizableBlockWithBarrierType],
        collectionStats.numEmptySmallBlocks[HeapBlock::SmallLeafBlockType] +
            collectionStats.numEmptySmallBlocks[HeapBlock::MediumLeafBlockType],
        collectionStats.numZeroedOutSmallBlocks);
}

void Recycler::PrintCollectStats() {
    Output::Print(u"Collection Stats:\n");

    PrintHeuristicCollectionStats();
    PrintMarkCollectionStats();
    PrintBackgroundCollectionStats();

    size_t freeCount = collectionStats.objectSweptCount - collectionStats.objectSweptFreeListCount;
    size_t freeBytes = collectionStats.objectSweptBytes - collectionStats.objectSweptFreeListBytes;

    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"Rescan  : %5s %6s %10s | Track   : %5s | ", u"Pages", u"Count", u"Bytes", u"Count");
    Output::Print(u"Sweep     : %7s | SweptObj  : %5s %5s %10s\n", u"Count", u"Count", u"%%", u"Bytes");
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"  Small : ");
    Output::Print(u"%5d %6d %10d | ", collectionStats.markData.rescanPageCount,
                  collectionStats.markData.rescanObjectCount, collectionStats.markData.rescanObjectByteCount);
    Output::Print(u"Process : %5d | ", collectionStats.trackedObjectCount);
    Output::Print(u" Scan     : %7d |  Free     : %6d %5.1f %10d\n", collectionStats.objectSweepScanCount, freeCount,
                  static_cast<double>(freeCount) / static_cast<double>(collectionStats.objectSweptCount) * 100,
                  freeBytes);

    Output::Print(u"  Large : ");
    Output::Print(u"%5d %6d %10d | ", collectionStats.markData.rescanLargePageCount,
                  collectionStats.markData.rescanLargeObjectCount, collectionStats.markData.rescanLargeByteCount);
    Output::Print(u"Client  : %5d | ", collectionStats.clientTrackedObjectCount);
    Output::Print(u" Finalize : %7d |  Free List: %6d %5.1f %10d\n", collectionStats.finalizeSweepCount,
                  collectionStats.objectSweptFreeListCount,
                  static_cast<double>(collectionStats.objectSweptFreeListCount) /
                      static_cast<double>(collectionStats.objectSweptCount) * 100,
                  collectionStats.objectSweptFreeListBytes);

    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");
    Output::Print(u"SweptBlk:  Live  Free Total Free%% : Swept Swept%% : CSwpt CSwpt%%");
    if (this->enablePartialCollect) {
        Output::Print(u" | Partial    : Count      Bytes     Existing");
    }
    Output::Print(u"\n");
    Output::Print(u"---------------------------------------------------------------------------------------------------"
                  u"------------\n");

    PrintHeapBlockStats(u"Small", HeapBlock::SmallNormalBlockType);
    if (this->enablePartialCollect) {
        Output::Print(u" |  Reuse     : %5d %10d %10d",
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::SmallNormalBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::MediumNormalBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::SmallNormalBlockType] *
                              AutoSystemInfo::PageSize -
                          collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::SmallNormalBlockType]);
    }
    Output::Print(u"\n");
    PrintHeapBlockStats(u"SmFin", HeapBlock::SmallFinalizableBlockType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockType]);
    }
    Output::Print(u"\n");

    PrintHeapBlockStats(u"SmSWB", HeapBlock::SmallNormalBlockWithBarrierType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallNormalBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallNormalBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallNormalBlockWithBarrierType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallNormalBlockWithBarrierType]);
    }
    Output::Print(u"\n");
    PrintHeapBlockStats(u"SmFin", HeapBlock::SmallFinalizableBlockWithBarrierType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockWithBarrierType] *
                    AutoSystemInfo::PageSize -
                collectionStats
                    .smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockWithBarrierType]);
    }
    Output::Print(u"\n");

    // TODO: This seems suspicious- why are we looking at smallNonLeaf while print out leaf...
    PrintHeapBlockStats(u"SmLeaf", HeapBlock::SmallLeafBlockType);
    if (this->enablePartialCollect) {
        Output::Print(u" |  ReuseFin  : %5d %10d %10d",
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::SmallFinalizableBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::SmallFinalizableBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::SmallFinalizableBlockType] *
                              AutoSystemInfo::PageSize -
                          collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::SmallFinalizableBlockType]);
    }
    Output::Print(u"\n");

    PrintHeapBlockStats(u"Medium", HeapBlock::MediumNormalBlockType);
    if (this->enablePartialCollect) {
        Output::Print(u" |  Reuse     : %5d %10d %10d",
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::MediumNormalBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::MediumNormalBlockType],
                      collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::MediumNormalBlockType] *
                              AutoSystemInfo::PageSize -
                          collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::MediumNormalBlockType]);
    }
    Output::Print(u"\n");
    PrintHeapBlockStats(u"MdFin", HeapBlock::MediumFinalizableBlockType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumFinalizableBlockType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumFinalizableBlockType]);
    }
    Output::Print(u"\n");

    PrintHeapBlockStats(u"MdSWB", HeapBlock::MediumNormalBlockWithBarrierType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumNormalBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumNormalBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumNormalBlockWithBarrierType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumNormalBlockWithBarrierType]);
    }
    Output::Print(u"\n");
    PrintHeapBlockStats(u"MdFin", HeapBlock::MediumFinalizableBlockWithBarrierType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  Unused    : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumFinalizableBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumFinalizableBlockWithBarrierType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::MediumFinalizableBlockWithBarrierType] *
                    AutoSystemInfo::PageSize -
                collectionStats
                    .smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::MediumFinalizableBlockWithBarrierType]);
    }
    Output::Print(u"\n");

    // TODO: This seems suspicious- why are we looking at smallNonLeaf while print out leaf...
    PrintHeapBlockStats(u"MdLeaf", HeapBlock::MediumNormalBlockType);
    if (this->enablePartialCollect) {
        Output::Print(
            u" |  ReuseFin  : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::MediumFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::MediumFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialReuseCount[HeapBlock::MediumFinalizableBlockType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialReuseBytes[HeapBlock::MediumFinalizableBlockType]);
    }
    Output::Print(u"\n");

    // TODO: This can't possibly be correct...check on this later
    PrintHeapBlockStats(u"Large", HeapBlock::LargeBlockType);
    if (this->enablePartialCollect) {
        Output::Print(
            u"                               |  UnusedFin : %5d %10d %10d",
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockType],
            collectionStats.smallNonLeafHeapBlockPartialUnusedCount[HeapBlock::SmallFinalizableBlockType] *
                    AutoSystemInfo::PageSize -
                collectionStats.smallNonLeafHeapBlockPartialUnusedBytes[HeapBlock::SmallFinalizableBlockType]);
    }
    Output::Print(u"\n");

    PrintMemoryStats();

    Output::Flush();
}
#endif

HeapBlockMap &Recycler::GetHeapBlockMap() { return impl_->heap_block_map_; }

WeakReferenceHashTable<PrimePolicy> &Recycler::GetWeakReferenceMap() { return impl_->weak_reference_map_; }

SList<RecyclerWeakReferenceRegion, HeapAllocator> &Recycler::GetWeakReferenceRegionList() {
    return impl_->weak_reference_region_list_;
}

void Recycler::VerifyPageHeapFillAfterAlloc(char *memBlock, size_t size, ObjectInfoBits attributes) {
    Assert(memBlock != nullptr);
    if (IsPageHeapEnabled()) {
        HeapBlock *heapBlock = this->FindHeapBlock(memBlock);
        Assert(heapBlock);
        if (heapBlock->IsLargeHeapBlock()) {
            LargeHeapBlock *largeHeapBlock = static_cast<LargeHeapBlock *>(heapBlock);
            if (largeHeapBlock->InPageHeapMode()
#ifdef RECYCLER_NO_PAGE_REUSE
                && !largeHeapBlock->GetPageAllocator(largeHeapBlock->heapInfo)->IsPageReuseDisabled()
#endif
            ) {
                largeHeapBlock->VerifyPageHeapPattern();
            }
        }
    }
}

MarkContext &Recycler::GetMarkContext() { return impl_->mark_context_; }

#ifdef RECYCLER_ZERO_MEM_CHECK
void Recycler::VerifyZeroFill(void *address, size_t size) {
    byte expectedFill = 0;
#ifdef RECYCLER_MEMORY_VERIFY
    if (this->VerifyEnabled()) {
        expectedFill = Recycler::VerifyMemFill;
    }
#endif

    Assert(Verifier::IsAll(static_cast<byte *>(address), size, expectedFill));
}

void Recycler::VerifyLargeAllocZeroFill(void *address, size_t size, ObjectInfoBits attributes) {
    // Large allocs will have already written the dummy vtable at the beginning of the allocation
    // if either FinalizeBit or TrackBit attributes were set. Skip the verify for that memory
    // if that is the case.
    if ((attributes & (FinalizeBit | TrackBit)) != 0) {
        // Verify that it really is the dummy v-table before skipping it.
        DummyVTableObject dummy;
        Assert((*reinterpret_cast<void **>(&dummy)) == *static_cast<void **>(address));

        address = static_cast<char *>(address) + sizeof(DummyVTableObject);
        size -= sizeof(DummyVTableObject);
    }
    VerifyZeroFill(address, size);
}

#endif

#ifdef RECYCLER_MEMORY_VERIFY
void Recycler::FillCheckPad(void *address, size_t size, size_t alignedAllocSize, bool objectAlreadyInitialized) {
    if (this->VerifyEnabled()) {
        void *addressToVerify = address;
        size_t sizeToVerify = alignedAllocSize;

        if (objectAlreadyInitialized) {
            addressToVerify = (static_cast<char *>(address) + size);
            sizeToVerify = (alignedAllocSize - size);
        } else {
            // It could be the case that an uninitialized object already has a dummy vtable installed
            // at the beginning of the address. If that is the case, we can't verify the fill pattern
            // on that memory, since it's already been initialized.
            // Note that FillPadNoCheck will skip over the first sizeof(FreeObject) bytes, which
            // prevents overwriting of the vtable.
            static_assert(sizeof(DummyVTableObject) == sizeof(void *),
                          "Incorrect size for a DummyVTableObject - it must contain a single v-table pointer");
            DummyVTableObject dummy;
            if (*reinterpret_cast<void **>(&dummy) == *static_cast<void **>(address)) {
                addressToVerify = static_cast<char *>(address) + sizeof(DummyVTableObject);
                sizeToVerify = alignedAllocSize - sizeof(DummyVTableObject);
            }
        }

        // Actually this is filling the non-pad to zero
        VerifyCheckFill(addressToVerify, sizeToVerify - sizeof(size_t));

        FillPadNoCheck(address, size, alignedAllocSize, objectAlreadyInitialized);
    }
}

void Recycler::FillPadNoCheck(void *address, size_t size, size_t alignedAllocSize, bool objectAlreadyInitialized) {
    // Ignore the first word
    if (!objectAlreadyInitialized && size > sizeof(FreeObject)) {
        memset(static_cast<char *>(address) + sizeof(FreeObject), 0, size - sizeof(FreeObject));
    }

    // write the pad size at the end;
    *reinterpret_cast<size_t *>(static_cast<char *>(address) + alignedAllocSize - sizeof(size_t)) =
        alignedAllocSize - size;
}

void Recycler::Verify(Js::Phase phase) {
    if (verifyEnabled && (!this->CollectionInProgress())) {
        if (GetRecyclerFlagsTable().RecyclerVerify.IsEnabled(phase)) {
            impl_->auto_heap_.Verify();
        }
    }
}

void Recycler::VerifyCheck(bool cond, std::string_view msg, void *address, void *corruptedAddress) {
    if (!cond) {
        chakra::Logger::error(std::format("RECYCLER CORRUPTION: StartAddress={} CorruptedAddress={}: {}", address,
                                          corruptedAddress, msg));
        Js::Throw::FatalInternalError();
    }
}

void Recycler::VerifyCheckFill(void *address, size_t size) {
    Assert(Verifier::IsAll(static_cast<byte *>(address), size, Recycler::VerifyMemFill));
}

void Recycler::VerifyCheckPadExplicitFreeList(void *address, size_t size) {
    size_t *paddingAddress = reinterpret_cast<size_t *>(static_cast<byte *>(address) + size - sizeof(size_t));
    size_t padding = *paddingAddress;

#pragma warning(suppress : 4310)
    Assert(
        padding !=
        0xCACACACACACACACA); // Explicit free objects have to have been initialized at some point before they were freed

    Recycler::VerifyCheck(padding >= verifyPad + sizeof(size_t) && padding < size, "Invalid padding size", address,
                          paddingAddress);
    for (byte *i = static_cast<byte *>(address) + size - padding; i < reinterpret_cast<byte *>(paddingAddress); i++) {
        Recycler::VerifyCheck(*i == Recycler::VerifyMemFill, "buffer overflow", address, i);
    }
}

void Recycler::VerifyCheckPad(void *address, size_t size) {
    size_t *paddingAddress = reinterpret_cast<size_t *>(static_cast<byte *>(address) + size - sizeof(size_t));
    size_t padding = *paddingAddress;

#pragma warning(suppress : 4310)
    if (padding == 0xCACACACACACACACA) {
        // Nascent block have objects that are not initialized with pad size
        Recycler::VerifyCheckFill(address, size);
        return;
    }
    Recycler::VerifyCheck(padding >= verifyPad + sizeof(size_t) && padding < size, "Invalid padding size", address,
                          paddingAddress);
    for (byte *i = static_cast<byte *>(address) + size - padding; i < reinterpret_cast<byte *>(paddingAddress); i++) {
        Recycler::VerifyCheck(*i == Recycler::VerifyMemFill, "buffer overflow", address, i);
    }
}
#endif

Recycler::AutoSetupRecyclerForNonCollectingMark::AutoSetupRecyclerForNonCollectingMark(Recycler &recycler,
                                                                                       bool setupForHeapEnumeration)
    : m_recycler(recycler), m_setupDone(false) {
    if (!setupForHeapEnumeration) {
        DoCommonSetup();
    }
}

void Recycler::AutoSetupRecyclerForNonCollectingMark::DoCommonSetup() {
    Assert(m_recycler.collectionState == CollectionStateNotCollecting ||
           m_recycler.collectionState == CollectionStateExit);
    Assert(!m_recycler.DoQueueTrackedObject());
    // We need to get out of partial collect before we do the mark because we
    // will mess with the free bit vector state
    // GC-CONSIDER: don't mess with the free bit vector?
    if (m_recycler.inPartialCollectMode) {
        m_recycler.FinishPartialCollect();
    }
    m_previousCollectionState = m_recycler.collectionState;
#ifdef RECYCLER_STATS
    m_previousCollectionStats = m_recycler.collectionStats;
    memset(&m_recycler.collectionStats, 0, sizeof(RecyclerCollectionStats));
#endif
    m_setupDone = true;
}

void Recycler::AutoSetupRecyclerForNonCollectingMark::SetupForHeapEnumeration() {
    Assert(!m_recycler.isHeapEnumInProgress);
    Assert(!m_recycler.allowAllocationDuringHeapEnum);
    m_recycler.EnsureNotCollecting();
    DoCommonSetup();
    m_recycler.ResetMarks(ResetMarkFlags_HeapEnumeration);
    m_recycler.SetCollectionState(CollectionStateNotCollecting);
    m_recycler.isHeapEnumInProgress = true;
    m_recycler.isCollectionDisabled = true;
}

Recycler::AutoSetupRecyclerForNonCollectingMark::~AutoSetupRecyclerForNonCollectingMark() {
    Assert(m_setupDone);
    Assert(!m_recycler.allowAllocationDuringHeapEnum);
#ifdef RECYCLER_STATS
    m_recycler.collectionStats = m_previousCollectionStats;
#endif
    m_recycler.SetCollectionState(m_previousCollectionState);
    m_recycler.isHeapEnumInProgress = false;
    m_recycler.isCollectionDisabled = false;
}

#ifdef RECYCLER_DUMP_OBJECT_GRAPH
bool Recycler::DumpObjectGraph(RecyclerObjectGraphDumper::Param *param) {
    bool succeeded = false;
    bool isExited = (this->collectionState == CollectionStateExit);
    if (isExited) {
        this->SetCollectionState(CollectionStateNotCollecting);
    }
    if (this->collectionState != CollectionStateNotCollecting) {
        Output::Print(u"Can't dump object graph when collecting\n");
        Output::Flush();
        return succeeded;
    }
    BEGIN_NO_EXCEPTION {
        RecyclerObjectGraphDumper objectGraphDumper(this, param);

        Recycler::AutoSetupRecyclerForNonCollectingMark AutoSetupRecyclerForNonCollectingMark(*this);
        AutoRestoreValue<bool> skipStackToggle(&this->skipStack, this->skipStack || (param && param->skipStack));

        this->Mark();

        this->objectGraphDumper = nullptr;
#ifdef RECYCLER_STATS
        if (param) {
            param->stats = this->collectionStats;
        }
#endif
        succeeded = !objectGraphDumper.isOutOfMemory;
    }
    END_NO_EXCEPTION

    if (isExited) {
        this->SetCollectionState(CollectionStateExit);
    }

    if (!succeeded) {
        Output::Print(u"Out of memory dumping object graph\n");
    }
    Output::Flush();
    return succeeded;
}

void Recycler::DumpObjectDescription(void *objectAddress) { Output::Print(u"Address %p", objectAddress); }
#endif

bool Recycler::IsObjectMarked(void *candidate) const { return impl_->heap_block_map_.IsMarked(candidate); }

#ifdef RECYCLER_STRESS
// All stress mode collect art implicitly instantiate here
bool Recycler::StressCollectNow() {
    if (this->recyclerStress) {
        this->CollectNow<CollectStress>();
        return true;
    }
    return false;
}
#endif // RECYCLER_STRESS

HeapBlock *Recycler::FindHeapBlock(void *candidate) {
    if ((size_t)candidate < 0x10000) {
        return nullptr;
    }

    if (!HeapInfo::IsAlignedAddress(candidate)) {
        return nullptr;
    }
    return impl_->heap_block_map_.GetHeapBlock(candidate);
}

#ifdef RECYCLER_VERIFY_MARK
void Recycler::VerifyMark() {
    VerifyMarkRoots();
    // Can't really verify stack since the recycler code between ScanStack to now may have introduce false references.
    // VerifyMarkStack();
    impl_->auto_heap_.VerifyMark();
}

void Recycler::VerifyMarkRoots() {
    {
        this->VerifyMark(transientPinnedObject);
        impl_->pinned_object_map_.Map([this](void *obj, PinRecord const &refCount) {
            if (refCount == 0) {
                Assert(this->hasPendingUnpinnedObject);
            } else {
                // Use the pinrecord as the source reference
                this->VerifyMark(obj);
            }
        });
    }

    DList<GuestArenaAllocator, HeapAllocator>::Iterator guestArenaIter(&impl_->guest_arena_list_);
    while (guestArenaIter.Next()) {
        if (guestArenaIter.Data().pendingDelete) {
            Assert(this->hasPendingDeleteGuestArena);
        } else {
            VerifyMarkArena(&guestArenaIter.Data());
        }
    }

    DList<ArenaData *, HeapAllocator>::Iterator externalGuestArenaIter(&impl_->external_guest_arena_list_);
    while (externalGuestArenaIter.Next()) {
        VerifyMarkArena(externalGuestArenaIter.Data());
    }

    // We can't check external roots here
}

void Recycler::VerifyMarkArena(ArenaData *alloc) {
    VerifyMarkBigBlockList(alloc->GetBigBlocks(false));
    VerifyMarkBigBlockList(alloc->GetFullBlocks());
    VerifyMarkArenaMemoryBlockList(alloc->GetMemoryBlocks());
}

void Recycler::VerifyMarkBigBlockList(BigBlock *memoryBlocks) {
    BigBlock *blockp = memoryBlocks;
    while (blockp != NULL) {
        void **base = reinterpret_cast<void **>(blockp->GetBytes());
        size_t slotCount = blockp->currentByte / sizeof(void *);
        for (size_t i = 0; i < slotCount; i++) {
            VerifyMark(base[i]);
        }
        blockp = blockp->nextBigBlock;
    }
}

void Recycler::VerifyMarkArenaMemoryBlockList(ArenaMemoryBlock *memoryBlocks) {
    ArenaMemoryBlock *blockp = memoryBlocks;
    while (blockp != NULL) {
        void **base = reinterpret_cast<void **>(blockp->GetBytes());
        size_t slotCount = blockp->nbytes / sizeof(void *);
        for (size_t i = 0; i < slotCount; i++) {
            VerifyMark(base[i]);
        }
        blockp = blockp->next;
    }
}

bool Recycler::VerifyMark(void *target) { return VerifyMark(nullptr, target); }

// objectAddress is nullptr in case of roots
bool Recycler::VerifyMark(void *objectAddress, void *target) {
    void *realAddress;
    HeapBlock *heapBlock;
    if (this->enableScanInteriorPointers) {
        heapBlock = impl_->heap_block_map_.GetHeapBlock(target);
        if (heapBlock == nullptr) {
            return false;
        }
        realAddress = heapBlock->GetRealAddressFromInterior(target);
        if (realAddress == nullptr) {
            return false;
        }
    } else {
        heapBlock = this->FindHeapBlock(target);
        if (heapBlock == nullptr) {
            return false;
        }
        realAddress = target;
    }
    return heapBlock->VerifyMark(objectAddress, realAddress);
}
#endif

ArenaAllocator *Recycler::CreateGuestArena(char16_t const *name, void (*outOfMemoryFunc)()) {
    // Note, guest arenas use the large block allocator.
    return impl_->guest_arena_list_.PrependNode(&HeapAllocator::Instance, name,
                                                this->GetDefaultHeapInfo()->GetRecyclerLargeBlockPageAllocator(),
                                                outOfMemoryFunc);
}

void Recycler::DeleteGuestArena(ArenaAllocator *arenaAllocator) {
    GuestArenaAllocator *guestArenaAllocator = static_cast<GuestArenaAllocator *>(arenaAllocator);
    if (this->hasPendingConcurrentFindRoot) {
        // We are doing concurrent find root, don't modify the list and mark the arena to be delete
        // later when we do find root in thread.
        Assert(impl_->guest_arena_list_.HasElement(guestArenaAllocator));
        this->hasPendingDeleteGuestArena = true;
        guestArenaAllocator->pendingDelete = true;
    } else {
        impl_->guest_arena_list_.RemoveElement(&HeapAllocator::Instance, guestArenaAllocator);
    }

    // Any time a root is removed during a GC, it indicates that an exhaustive
    // collection is likely going to have work to do so trigger an exhaustive
    // candidate GC to indicate this fact
    this->CollectNow<CollectExhaustiveCandidate>();
}

ArenaData **Recycler::RegisterExternalGuestArena(ArenaData *guestArena) {
    return impl_->external_guest_arena_list_.PrependNode(&NoThrowHeapAllocator::Instance, guestArena);
}

void Recycler::UnregisterExternalGuestArena(ArenaData *guestArena) {
    impl_->external_guest_arena_list_.Remove(&NoThrowHeapAllocator::Instance, guestArena);

    // Any time a root is removed during a GC, it indicates that an exhaustive
    // collection is likely going to have work to do so trigger an exhaustive
    // candidate GC to indicate this fact
    this->CollectNow<CollectExhaustiveCandidate>();
}

void Recycler::UnregisterExternalGuestArena(ArenaData **guestArena) {
    impl_->external_guest_arena_list_.RemoveElement(&NoThrowHeapAllocator::Instance, guestArena);

    // Any time a root is removed during a GC, it indicates that an exhaustive
    // collection is likely going to have work to do so trigger an exhaustive
    // candidate GC to indicate this fact
    this->CollectNow<CollectExhaustiveCandidate>();
}

#ifdef PROFILE_EXEC
ArenaAllocator *Recycler::AddBackgroundProfilerArena() {
    return impl_->background_profiler_arena_.PrependNode(&HeapAllocator::Instance, u"BgGCProfiler",
                                                     &impl_->background_profiler_page_allocator_, Js::Throw::OutOfMemory);
}

void Recycler::ReleaseBackgroundProfilerArena(ArenaAllocator *arena) {
    impl_->background_profiler_arena_.RemoveElement(&HeapAllocator::Instance, arena);
}

void Recycler::SetProfiler(Js::Profiler *profiler, Js::Profiler *backgroundProfiler) {
    this->profiler = profiler;
    this->backgroundProfiler = backgroundProfiler;
}
#endif

bool Recycler::ProcessObjectBeforeCollectCallbacks(bool atShutdown /*= false*/) {
    if (this->objectBeforeCollectCallbackList == nullptr) {
        return false; // no callbacks
    }
    Assert(atShutdown || this->IsMarkState());

    Assert(!this->IsInObjectBeforeCollectCallback());
    AutoRestoreValue<ObjectBeforeCollectCallbackState> autoInObjectBeforeCollectCallback(
        &objectBeforeCollectCallbackState,
        atShutdown ? ObjectBeforeCollectCallback_Shutdown : ObjectBeforeCollectCallback_Normal);

    // The callbacks may register/unregister callbacks while we are enumerating the current map. To avoid
    // conflicting usage of the callback map, we swap it out. New registration will go to a new map.
    std::unique_ptr<ObjectBeforeCollectCallbackList, std::function<void(ObjectBeforeCollectCallbackList *)>>
        oldCallbackList{objectBeforeCollectCallbackList, [this](ObjectBeforeCollectCallbackList *callbackList) {
                            DeleteObject<ArenaAllocator>(&impl_->object_before_collect_callback_arena_, callbackList);
                        }};
    this->objectBeforeCollectCallbackList = nullptr;

    bool hasRemainingCallbacks = false;
    FOREACH_SLIST_ENTRY_EDITING(ObjectBeforeCollectCallbackData, data, oldCallbackList, iter) {
        bool remove = true;
        if (data.callback != nullptr) {
            void *object = data.object;
            if (atShutdown || !this->IsObjectMarked(object)) {
                if (data.callbackWrapper != nullptr) {
                    data.callbackWrapper(data.callback, object, data.callbackState, data.threadContext);
                } else {
                    data.callback(object, data.callbackState);
                }
            } else {
                hasRemainingCallbacks = true;
                remove = false; // Do not remove this entry, remaining callback for future
            }
        }
        if (remove) {
            iter.RemoveCurrent();
        }
    }
    NEXT_SLIST_ENTRY_EDITING;

    // Merge back remaining callbacks if any
    if (hasRemainingCallbacks) {
        if (this->objectBeforeCollectCallbackList == nullptr) {
            this->objectBeforeCollectCallbackList = oldCallbackList.release();
        } else {
            // Swap back, since old list is likely larger
            ObjectBeforeCollectCallbackList *tmp = oldCallbackList.release();
            oldCallbackList = std::unique_ptr<ObjectBeforeCollectCallbackList,
                                              std::function<void(ObjectBeforeCollectCallbackList *)>>{
                this->objectBeforeCollectCallbackList, [this](ObjectBeforeCollectCallbackList *callbackList) {
                    DeleteObject<ArenaAllocator>(&impl_->object_before_collect_callback_arena_, callbackList);
                }};
            this->objectBeforeCollectCallbackList = tmp;

            try {
                AUTO_NESTED_HANDLED_EXCEPTION_TYPE(ExceptionType_OutOfMemory);
                oldCallbackList->Map([&](const ObjectBeforeCollectCallbackData &data) {
                    this->objectBeforeCollectCallbackList->Push(data);
                });
            } catch (Js::OutOfMemoryException) {
                // can't recover from OOM here
                AssertOrFailFast(UNREACHED);
            }
        }
    }

    return true; // maybe called callbacks
}

void Recycler::ClearObjectBeforeCollectCallbacks() {
    // This is called at shutting down. All objects will be gone. Invoke each registered callback if any.
    ProcessObjectBeforeCollectCallbacks(/*atShutdown*/ true);
    Assert(objectBeforeCollectCallbackList == nullptr);
}

void Recycler::NotifyFree(char *address, size_t size) {
#ifdef RECYCLER_MEMORY_VERIFY
    if (this->VerifyEnabled()) {
        VerifyCheckPad(address, size);
    }
#endif

#ifdef RECYCLER_STATS
    collectionStats.objectSweptCount++;
    collectionStats.objectSweptBytes += size;

    if (!isForceSweeping) {
        collectionStats.objectSweptFreeListCount++;
        collectionStats.objectSweptFreeListBytes += size;
    }
#endif
}

void Recycler::RegisterPendingWriteBarrierBlock(void *address, size_t bytes) {
    impl_->pending_write_barrier_block_map_.Item(address, bytes);
    RecyclerWriteBarrierManager::WriteBarrier(address, bytes);
}

void Recycler::UnRegisterPendingWriteBarrierBlock(void *address) { impl_->pending_write_barrier_block_map_.Remove(address); }

#if DBG
void Recycler::WBVerifyBitIsSet(char *addr, char *target) {
    std::unique_lock<std::recursive_mutex> lock(recyclerListLock);
    Recycler *recycler = Recycler::recyclerList;
    while (recycler) {
        auto heapBlock = recycler->FindHeapBlock(
            reinterpret_cast<void *>(reinterpret_cast<unsigned long>(addr) & ~HeapInfo::ObjectAlignmentMask));
        if (heapBlock) {
            heapBlock->WBVerifyBitIsSet(addr);
            break;
        }
        recycler = recycler->next;
    }
}

bool Recycler::WBCheckIsRecyclerAddress(char *addr) {
    std::unique_lock<std::recursive_mutex> lock(recyclerListLock);
    Recycler *recycler = Recycler::recyclerList;
    while (recycler) {
        auto heapBlock = recycler->FindHeapBlock(
            reinterpret_cast<void *>(reinterpret_cast<unsigned long>(addr) & ~HeapInfo::ObjectAlignmentMask));
        if (heapBlock) {
            return true;
        }
        recycler = recycler->next;
    }
    return false;
}
#endif

#ifdef RECYCLER_FINALIZE_CHECK
void Recycler::VerifyFinalize() {
    // We can't check this if we are marking
    Assert(!this->IsMarkState());

    size_t currentFinalizableObjectCount = this->impl_->auto_heap_.GetFinalizeCount();
#if DBG
    Assert(currentFinalizableObjectCount == this->collectionStats.finalizeCount);
#else
    if (currentFinalizableObjectCount != > this->collectionStats.finalizeCount) {
        Output::Print(u"ERROR: Recycler dropped some finalizable objects");
        DebugBreak();
    }
#endif
}
#endif

bool Recycler::DoExternalAllocation(size_t size, const std::function<bool()> &externalAllocFunc) {
    // Request external memory allocation
    if (!RequestExternalMemoryAllocation(size)) {
        // Attempt to free some memory then try again
        CollectNow<CollectOnTypedArrayAllocation>();
        if (!RequestExternalMemoryAllocation(size)) {
            return false;
        }
    }

    struct AutoExternalAllocation {
        bool allocationSucceeded = false;
        Recycler *recycler;
        size_t size;

        AutoExternalAllocation(Recycler *recycler, size_t size) : recycler(recycler), size(size) {}

        // In case the externalAllocFunc throws or fails, the destructor will report the failure
        ~AutoExternalAllocation() {
            if (!allocationSucceeded)
                recycler->ReportExternalMemoryFailure(size);
        }
    };

    AutoExternalAllocation externalAllocation(this, size);
    if (externalAllocFunc()) {
        externalAllocation.allocationSucceeded = true;
        return true;
    }
    return false;
}

template char *Recycler::AllocWithAttributesInlined<static_cast<Memory::ObjectInfoBits>(32), false>(size_t);
template void Recycler::AddSmallAllocator<SmallLeafHeapBlock>(SmallHeapBlockAllocator<SmallLeafHeapBlock> *,
                                                              unsigned long);
template void Recycler::RemoveSmallAllocator<SmallLeafHeapBlock>(SmallHeapBlockAllocator<SmallLeafHeapBlock> *,
                                                                 unsigned long);
} // namespace Memory

template _Ret_notnull_ void *operator new<Memory::Recycler>(size_t byteSize, Memory::Recycler *alloc,
                                                            char *(Memory::Recycler::*AllocFunc)(size_t));
