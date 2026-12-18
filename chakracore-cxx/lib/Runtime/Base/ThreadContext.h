//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Base/CallInfo.h"
#include "Base/ThreadConfiguration.h"

#include <cstdint>

#include "Base/AutoReentrancyHandler.h"
#include "Base/ThreadContextFlags.h"
#include "Language/ThreadCacheRegistry.h"
#include "Library/ImplicitCallFlags.h"

#include <memory>

namespace Js {
class ScriptContext;
struct InlineCache;
class CodeGenRecyclableData;
class DelayedFreeArrayBuffer;
class RecyclableObject;
} // namespace Js

struct IAuthorFileContext;

class HostScriptContext;
class ScriptSite;
class ThreadServiceWrapper;
struct IActiveScriptProfilerHeapEnum;
class StackProber;

enum DisableImplicitFlags : uint8_t
{
    DisableImplicitNoFlag               = 0x00,
    DisableImplicitCallFlag             = 0x01,
    DisableImplicitExceptionFlag        = 0x02,
    DisableImplicitCallAndExceptionFlag = DisableImplicitCallFlag | DisableImplicitExceptionFlag
};

const int LS_MAX_STACK_SIZE_KB = 300;

class ThreadContext;

#define PROBE_STACK(scriptContext, size) ((scriptContext)->GetThreadContext()->ProbeStack(size, scriptContext))
#define PROBE_STACK_NO_DISPOSE(scriptContext, size) ((scriptContext)->GetThreadContext()->ProbeStackNoDispose(size, scriptContext))
#define PROBE_STACK_PARTIAL_INITIALIZED_INTERPRETER_FRAME(scriptContext, size) ((scriptContext)->GetThreadContext()->ProbeStack(size, scriptContext, __builtin_return_address(0)))
#define PROBE_STACK_PARTIAL_INITIALIZED_BAILOUT_FRAME(scriptContext, size, returnAddress) ((scriptContext)->GetThreadContext()->ProbeStack(size, scriptContext, returnAddress))
#define PROBE_STACK_CALL(scriptContext, obj, size) ((scriptContext)->GetThreadContext()->ProbeStack(size, obj, scriptContext))
#define AssertInScript() Assert(ThreadContext::GetContextForCurrentThread()->IsScriptActive());
#define AssertNotInScript() Assert(!ThreadContext::GetContextForCurrentThread()->IsScriptActive());

#define LEAVE_SCRIPT_START_EX(scriptContext, stackProbe, leaveForHost, isFPUControlRestoreNeeded) \
        { \
            void * __frameAddr = nullptr; \
            GET_CURRENT_FRAME_ID(__frameAddr); \
            Js::LeaveScriptObject<stackProbe, leaveForHost, isFPUControlRestoreNeeded> __leaveScriptObject(scriptContext, __frameAddr); \
            AutoReentrancyHandler autoReentrancyHandler(scriptContext->GetThreadContext());
#define LEAVE_SCRIPT_END_EX(scriptContext) \
            if (scriptContext != nullptr) \
                {   \
                    scriptContext->GetThreadContext()->DisposeOnLeaveScript(); \
                }\
        }

#define LEAVE_SCRIPT_IF_ACTIVE(scriptContext, externalCall) \
        if (scriptContext->GetThreadContext()->IsScriptActive()) \
        { \
            BEGIN_LEAVE_SCRIPT(scriptContext); \
            externalCall \
            END_LEAVE_SCRIPT(scriptContext); \
        } \
        else \
        { \
            DECLARE_EXCEPTION_CHECK_DATA \
            SAVE_EXCEPTION_CHECK \
            externalCall \
            RESTORE_EXCEPTION_CHECK \
        }

#define ENTER_SCRIPT_IF(scriptContext, doCleanup, isCallRoot, hasCaller, condition, block) \
        if (condition) \
        { \
            BEGIN_ENTER_SCRIPT(scriptContext, doCleanup, isCallRoot, hasCaller); \
            block \
            END_ENTER_SCRIPT \
        } \
        else \
        { \
            block \
        }

#define BEGIN_LEAVE_SCRIPT(scriptContext) \
        LEAVE_SCRIPT_START_EX(scriptContext, /* stackProbe */ true, /* leaveForHost */ true, /* isFPUControlRestoreNeeded */ false)

#define BEGIN_LEAVE_SCRIPT_SAVE_FPU_CONTROL(scriptContext) \
        LEAVE_SCRIPT_START_EX(scriptContext, /* stackProbe */ true, /* leaveForHost */ true, /* isFPUControlRestoreNeeded */ true)

// BEGIN_LEAVE_SCRIPT_INTERNAL is used when there are no explicit external call after leave script,
// but we might have external call when allocation memory doing QC or GC Dispose, which may enter script again.
// This will record the reentry as an implicit call (ImplicitCall_AsyncHostOperation)
#define BEGIN_LEAVE_SCRIPT_INTERNAL(scriptContext) \
        LEAVE_SCRIPT_START_EX(scriptContext, /* stackProbe */ true, /* leaveForHost */ false, /* isFPUControlRestoreNeeded */ false)

#define BEGIN_LEAVE_SCRIPT_NO_STACK_PROBE(scriptContext) \
        LEAVE_SCRIPT_START_EX(scriptContext, /* stackProbe */ false, /* leaveForHost */ true, /* isFPUControlRestoreNeeded */ false)

#define END_LEAVE_SCRIPT(scriptContext) \
        LEAVE_SCRIPT_END_EX(scriptContext)

#define END_LEAVE_SCRIPT_RESTORE_FPU_CONTROL(scriptContext) \
        LEAVE_SCRIPT_END_EX(scriptContext)

#define END_LEAVE_SCRIPT_INTERNAL(scriptContext) \
        LEAVE_SCRIPT_END_EX(scriptContext)

#define END_LEAVE_SCRIPT_NO_STACK_PROBE(scriptContext) \
        LEAVE_SCRIPT_END_EX(scriptContext)

#define BEGIN_LEAVE_SCRIPT_WITH_EXCEPTION(scriptContext) \
        BEGIN_LEAVE_SCRIPT(scriptContext)

#define END_LEAVE_SCRIPT_WITH_EXCEPTION(scriptContext) \
        Assert(!scriptContext->HasRecordedException()); \
        END_LEAVE_SCRIPT(scriptContext)

#define BEGIN_SAFE_REENTRANT_CALL(threadContext) \
    { \
        AutoReentrancyHandler autoReentrancyHandler(threadContext);

#define END_SAFE_REENTRANT_CALL }

// Keep in sync with CollectGarbageCallBackFlags in scriptdirect.idl

enum RecyclerCollectCallBackFlags
{
    Collect_Begin                    = 0x01,
    Collect_Begin_Concurrent         = 0x11,
    Collect_Begin_Partial            = 0x21,
    Collect_Begin_Concurrent_Partial = Collect_Begin_Concurrent | Collect_Begin_Partial,
    Collect_End                      = 0x02,
    Collect_Wait                     = 0x04,     // callback can be from another thread
    Collect_Begin_Sweep              = 0x08
};
typedef void (*RecyclerCollectCallBackFunction)(void * context, RecyclerCollectCallBackFlags flags);

class NativeLibraryEntryRecord
{
public:
    struct Entry
    {
        Js::RecyclableObject* function;
        Js::CallInfo callInfo;
        const char16_t * name;
        void * addr;
        Entry* next;
    };

private:
    Entry* head;

public:
    NativeLibraryEntryRecord() : head(nullptr)
    {
    }

    const Entry* Peek() const
    {
        return head;
    }

    void Push(_In_ Entry* e)
    {
        e->next = head;
        head = e;
    }

    void Pop()
    {
        head = head->next;
    }
};

class AutoTagNativeLibraryEntry
{
private:
    NativeLibraryEntryRecord::Entry entry;

public:
    AutoTagNativeLibraryEntry(Js::RecyclableObject* function, Js::CallInfo callInfo, const char16_t * name, void* addr);
    ~AutoTagNativeLibraryEntry();
};

#define AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, name) \
    AutoTagNativeLibraryEntry __tag(function, callInfo, name, _AddressOfReturnAddress())

class ThreadContext :
    public DefaultRecyclerCollectionWrapper,
    public JsUtil::DoublyLinkedListElement<ThreadContext>,
    public ThreadContextInfo
{
private:
    struct PropertyGuardEntry;
    class ThreadContextImpl;

    std::shared_ptr<ThreadContextImpl> impl_;
public:
    static void GlobalInitialize();
    static const uint32_t NoThread = 0xFFFFFFFF;

    struct CollectCallBack
    {
        RecyclerCollectCallBackFunction callback;
        void * context;
    };

    struct AutoRestoreImplicitFlags
    {
        ThreadContext * threadContext;
        Js::ImplicitCallFlags savedImplicitCallFlags;
        DisableImplicitFlags savedDisableImplicitFlags;
        AutoRestoreImplicitFlags(ThreadContext *threadContext, Js::ImplicitCallFlags implicitCallFlags, DisableImplicitFlags disableImplicitFlags);
        ~AutoRestoreImplicitFlags();
    };

    void SetCurrentThreadId(uint32_t threadId);
    uint32_t GetCurrentThreadId() const;
    // Rental threading is always enabled for JSRT (i.e. not bound to a specific thread)
    void SetIsThreadBound();
    bool IsJSRT() const;
    bool IsThreadBound() const override;
    void SetStackProber(StackProber * stackProber);

    Js::ImplicitCallFlags TryWithDisabledImplicitCall(std::function<void()> fn);

    void * GetAddressOfStackLimitForCurrentThread() const;

    IActiveScriptProfilerHeapEnum * GetHeapEnum();
    void SetHeapEnum(IActiveScriptProfilerHeapEnum* newHeapEnum);
    void ClearHeapEnum();

    Js::PropertyRecord const *GetPropertyRecord(Js::PropertyId propertyId);

    bool IsNumericProperty(Js::PropertyId propertyId) override;

#ifdef ENABLE_WASM_SIMD
#if _M_AMD64
    // auxiliary SIMD values in memory to help JIT'ed code. E.g. used for Int8x16 shuffle.
    _x86_SIMDValue X86_TEMP_SIMD[SIMD_TEMP_SIZE];
    _x86_SIMDValue * GetSimdTempArea();
#endif
#endif

public:
    Js::PropertyRecord const * GetEmptyStringPropertyRecord();
    Js::PropertyId GetEmptyStringPropertyId();

private:
    const Js::PropertyRecord * emptyStringPropertyRecord;
    bool noScriptScope;

    static uint const MaxTemporaryArenaAllocators = 5;

    static std::recursive_mutex s_csThreadContext;

    StackProber * GetStackProber() const;
    size_t GetStackLimitForCurrentThread() const;
    void SetStackLimitForCurrentThread(size_t limit);

    // The current heap enumeration object being used during enumeration.
    IActiveScriptProfilerHeapEnum* heapEnum;

public:
    typedef JsUtil::BaseHashSet<const Js::PropertyRecord *, HeapAllocator, PowerOf2SizePolicy, const Js::PropertyRecord *,
        Js::PropertyRecordStringHashComparer, JsUtil::SimpleHashedEntry, JsUtil::AsymetricResizeLock> PropertyMap;
    PropertyMap * propertyMap;

    typedef JsUtil::BaseHashSet<Js::CaseInvariantPropertyListWithHashCode*, Recycler, PowerOf2SizePolicy, Js::CaseInvariantPropertyListWithHashCode*, JsUtil::NoCaseComparer, JsUtil::SimpleDictionaryEntry>
        PropertyNoCaseSetType;

private:
#if ENABLE_NATIVE_CODEGEN
    BVSparse<HeapAllocator> * m_jitNumericProperties;
#endif
    typedef JsUtil::BaseDictionary<uint, Js::SourceDynamicProfileManager*, Recycler, PowerOf2SizePolicy> SourceDynamicProfileManagerMap;
    typedef JsUtil::BaseDictionary<Js::HashedCharacterBuffer<char16_t>*, const Js::PropertyRecord*, Recycler, PowerOf2SizePolicy, Js::PropertyRecordStringHashComparer> SymbolRegistrationMap;

    class SourceDynamicProfileManagerCache
    {
    public:
        SourceDynamicProfileManagerCache() : refCount(0), sourceProfileManagerMap(nullptr) {}

        typename WriteBarrierFieldTypeTraits<SourceDynamicProfileManagerMap*>::Type sourceProfileManagerMap;
        void AddRef() { refCount++; }
        uint Release() { Assert(refCount > 0); return --refCount; }
    private:
        typename WriteBarrierFieldTypeTraits<uint>::Type refCount;              // For every script context using this cache, there is a ref count added.
    };

    typedef JsUtil::BaseDictionary<const char16_t*, SourceDynamicProfileManagerCache*, Recycler, PowerOf2SizePolicy> SourceProfileManagersByUrlMap;

    static ThreadContext * globalListLast;

    ThreadContextFlags threadContextFlags;
    uint32_t currentThreadId;
    mutable size_t stackLimitForCurrentThread;
    StackProber * stackProber;
    // Rental threading is always enabled for JSRT (i.e. not bound to a specific thread)
    bool isThreadBound;
    bool hasThrownPendingException;
    bool * hasBailedOutBitPtr;

    bool noJsReentrancy;
private:
    bool reentrancySafeOrHandled;
    bool isInReentrancySafeRegion;

    AllocationPolicyManager * allocationPolicyManager;

    JsUtil::ThreadService threadService;
#if ENABLE_NATIVE_CODEGEN
    PreReservedVirtualAllocWrapper preReservedVirtualAllocator;
#endif

    uint callRootLevel;

    // The thread page allocator is used by the recycler and need the background page queue
    PageAllocator::BackgroundPageQueue backgroundPageQueue;
    IdleDecommitPageAllocator pageAllocator;
    Recycler* recycler;

    // Fake RecyclerWeakReference for built-in properties
    class StaticPropertyRecordReference : public RecyclerWeakReference<const Js::PropertyRecord>
    {
    public:
        StaticPropertyRecordReference(const Js::PropertyRecord* propertyRecord)
        {
            strongRef = (char*)propertyRecord;
            strongRefHeapBlock = &CollectedRecyclerWeakRefHeapBlock::Instance;
        }
    };

    static const Js::PropertyRecord * const builtInPropertyRecords[];

    PropertyNoCaseSetType * caseInvariantPropertySet;

    Js::ScriptContext * rootPendingClose;
    Js::ScriptEntryExitRecord * entryExitRecord;
    Js::InterpreterStackFrame* leafInterpreterFrame;
    const Js::PropertyRecord * propertyNamesDirect[128];
    ArenaAllocator threadAlloc;
    ThreadServiceWrapper* threadServiceWrapper;
    uint functionCount;
    uint sourceInfoCount;
    void * tryHandlerAddrOfReturnAddr;
    enum RedeferralState
    {
        InitialRedeferralState,
        StartupRedeferralState,
        MainRedeferralState
    };
    RedeferralState redeferralState;
    uint gcSinceLastRedeferral;
    uint gcSinceCallCountsCollected;

    static const uint InitialRedeferralDelay = 5;
    static const uint StartupRedeferralCheckInterval = 10;
    static const uint StartupRedeferralInactiveThreshold = 5;
    static const uint MainRedeferralCheckInterval = 20;
    static const uint MainRedeferralInactiveThreshold = 10;

    Js::TypeId nextTypeId;
    uint32_t polymorphicCacheState;

#if ENABLE_NATIVE_CODEGEN
    JsUtil::JobProcessor *jobProcessor;
    Js::Var * bailOutRegisterSaveSpace;
#if DYNAMIC_INTERPRETER_THUNK || defined(ASMJS_PLAT)
    CustomHeap::InProcCodePageAllocators thunkPageAllocators;
#endif
    CustomHeap::InProcCodePageAllocators codePageAllocators;
#endif

    uint temporaryArenaAllocatorCount;
    uint temporaryGuestArenaAllocatorCount;

    ScriptSite* topLevelScriptSite;

    Js::ScriptContext *scriptContextList;
    bool scriptContextEverRegistered;
    static size_t processNativeCodeSize;
    size_t nativeCodeSize;
    size_t sourceCodeSize;

    PlatformAgnostic::DateTime::HiResTimer hTimer;

    int stackProbeCount;
    // Count stack probes and poll for continuation every n probes
    static const int StackProbePollThreshold = 1000;
    EXCEPTION_POINTERS exceptionInfo;
    uint32_t exceptionCode;

    ArenaAllocator inlineCacheThreadInfoAllocator;
    ArenaAllocator isInstInlineCacheThreadInfoAllocator;
    ArenaAllocator equivalentTypeCacheInfoAllocator;
    DListBase<Js::EntryPointInfo *> equivalentTypeCacheEntryPoints;

    typedef SList<Js::InlineCache*> InlineCacheList;
    typedef JsUtil::BaseDictionary<Js::PropertyId, InlineCacheList*, ArenaAllocator, PrimeSizePolicy> InlineCacheListMapByPropertyId;
    InlineCacheListMapByPropertyId protoInlineCacheByPropId;
    InlineCacheListMapByPropertyId storeFieldInlineCacheByPropId;

    uint registeredInlineCacheCount;
    uint unregisteredInlineCacheCount;
#if DBG
    uint totalUnregisteredCacheCount;
    uint arrayMutationSeed; // This is mostly to aid in debugging.
#endif

    typedef JsUtil::BaseDictionary<Js::Var, Js::IsInstInlineCache*, ArenaAllocator, PrimeSizePolicy> IsInstInlineCacheListMapByFunction;
    IsInstInlineCacheListMapByFunction isInstInlineCacheByFunction;

    Js::IsConcatSpreadableCache isConcatSpreadableCache;

    Js::NoSpecialPropertyThreadRegistry noSpecialPropertyRegistry;
    Js::OnlyWritablePropertyThreadRegistry onlyWritablePropertyRegistry;

    DListBase<CollectCallBack> collectCallBackList;
    std::recursive_mutex csCollectionCallBack;
    bool hasCollectionCallBack;
    bool isOptimizedForManyInstances;
    bool bgJit;

    // We report library code to profiler only if called directly by user code. Not if called by library implementation.
    bool isProfilingUserCode;

    bool isJsrtRuntime_;

    bool hasUnhandledException;
    bool hasCatchHandler;
    DisableImplicitFlags disableImplicitFlags;

    // Used for identifying that any particular time, the caller chain has try/catch blocks belong to the user code.
    // If all try/catch blocks in the current stack marked as non-user code then this member will remain false.
    bool hasCatchHandlerToUserCode;

    // Number of script context attached with probe manager.
    // This counter will be used as addref when the script context is created, this way we maintain the life of diagnostic object.
    // Once no script context available , diagnostic will go away.
    int32_t crefSContextForDiag;
    //
    // Regex globals
    //
    UnifiedRegex::StandardChars<uint8_t>* standardUTF8Chars;
    UnifiedRegex::StandardChars<char16_t>* standardUnicodeChars;

    Js::ImplicitCallFlags implicitCallFlags;

    thread_local static uint activeScriptSiteCount;
    bool isScriptActive;

    // When ETW rundown in background thread which needs to walk scriptContext/functionBody/entryPoint lists,
    // or when JIT thread is getting auxPtrs from function body, we should not be modifying the list of 
    // functionBody/entrypoints, or expanding the auxPtrs
    std::recursive_mutex csFunctionBody;

#ifdef __x86_64__
    friend class Js::Amd64StackFrame;
    Js::Amd64ContextsManager amd64ContextsManager;
    Js::Amd64ContextsManager* GetAmd64ContextsManager();
#endif

    typedef JsUtil::BaseDictionary<Js::DynamicType const *, void *, HeapAllocator, PowerOf2SizePolicy> DynamicObjectEnumeratorCacheMap;
    DynamicObjectEnumeratorCacheMap dynamicObjectEnumeratorCacheMap;

    NativeLibraryEntryRecord nativeLibraryEntry;

    // Indicates the current loop depth as observed by the interpreter. The interpreter causes this value to be updated upon
    // entering and leaving a loop.
    uint8_t loopDepth;

    const ThreadConfiguration configuration;

public:
    static ThreadContext * globalListFirst;

    static uint GetScriptSiteHolderCount();
    static uint IncrementActiveScriptSiteCount();
    static uint DecrementActiveScriptSiteCount();

    static ThreadContext *GetThreadContextList();
    void ValidateThreadContext();

    bool IsInScript() const;
    uint GetCallRootLevel() const;

    PageAllocator *GetPageAllocator();
    AllocationPolicyManager *GetAllocationPolicyManager() const;

    // used for diagnosing abnormally high number of closed, but still formally reachable script contexts
    // at the time of failfast due to allocation limits.
    // high number may indicate that context leaks have occured.
    uint closedScriptContextCount;

    enum VisibilityState : uint8_t
    {
        Undefined = 0,
        Visible = 1,
        NotVisible = 2
    };

    // indicates the visibility state of the hosting application/window/tab if known.
    VisibilityState visibilityState;

#if ENABLE_NATIVE_CODEGEN
    PreReservedVirtualAllocWrapper *GetPreReservedVirtualAllocator();
#if DYNAMIC_INTERPRETER_THUNK || defined(ASMJS_PLAT)
    CustomHeap::InProcCodePageAllocators *GetThunkPageAllocators();
#endif
    CustomHeap::InProcCodePageAllocators *GetCodePageAllocators();
#endif // ENABLE_NATIVE_CODEGEN

    std::recursive_mutex& GetFunctionBodyMutex();
    Js::IsConcatSpreadableCache* GetIsConcatSpreadableCache();

    void SetAbnormalExceptionRecord(EXCEPTION_POINTERS *exceptionInfo);
    void SetAbnormalExceptionCode(uint32_t exceptionInfo);
    uint32_t GetAbnormalExceptionCode() const;

    void *tridentLoadAddress;

    void* GetTridentLoadAddress() const;
    void SetTridentLoadAddress(void *loadAddress);

    Js::NoSpecialPropertyThreadRegistry* GetNoSpecialPropertyRegistry();
    Js::OnlyWritablePropertyThreadRegistry* GetOnlyWritablePropertyRegistry();

    Js::DelayedFreeArrayBuffer *GetScanStackCallback();

    BOOL HasPreviousHostScriptContext();
    HostScriptContext* GetPreviousHostScriptContext() ;
    void PushHostScriptContext(HostScriptContext* topProvider);
    HostScriptContext* PopHostScriptContext();

    void CheckScriptInterrupt();

    bool DoInterruptProbe(Js::FunctionBody *const func) const;
    bool DoInterruptProbe() const;
    bool EvalDisabled() const;
    bool NoJIT() const;
    bool NoDynamicThunks() const;

    Js::Var GetMemoryStat(Js::ScriptContext* scriptContext);
    Js::PropertyId handlerPropertyId = Js::Constants::NoProperty;

    uint GetScriptContextCount() const;
    Js::ScriptContext* GetScriptContextList() const;
    bool WasAnyScriptContextEverRegistered() const;

    void SetTopLevelScriptSite(ScriptSite* topScriptSite);
    ScriptSite * GetTopLevelScriptSite () const;

    bool AsyncHostOperationStart(void *) override;
    void AsyncHostOperationEnd(bool wasInAsync, void *) override;
#if DBG
    void CheckJsReentrancyOnDispose() override;
    bool IsInAsyncHostOperation() const;
#endif

    BOOL ReserveStaticTypeIds(int first, int last);
    Js::TypeId ReserveTypeIds(int count);
    Js::TypeId CreateTypeId();
    Js::TypeId GetNextTypeId() const;

    // Lookup the well known type registered with a Js::TypeId.
    //  wellKnownType:  The well known type which we should register
    //  typeId:   The type id to match
    //  returns:  true if the typeid is the wellKnownType
    template<WellKnownHostType wellKnownType>
    bool IsWellKnownHostType(Js::TypeId typeId)
    {
        static_assert(wellKnownType <= WellKnownHostType_Last);
        return wellKnownHostTypeIds[wellKnownType] == typeId;
    }

    uint32_t GetNextPolymorphicCacheState();

    ~ThreadContext();
    void MarkContextsForClose();
    void CloseForJSRT();

    void ShutdownThreads();
    PlatformAgnostic::DateTime::HiResTimer * GetHiResTimer();
    ArenaAllocator * GetThreadAlloc();
    static std::recursive_mutex& GetMutex();

    ThreadContext(AllocationPolicyManager * allocationPolicyManager = nullptr, JsUtil::ThreadService::ThreadServiceCallback threadServiceCallback = nullptr, bool enableExperimentalFeatures = false);
    ThreadContext(std::unique_ptr<AllocationPolicyManager> allocationPolicyManager, bool enableExperimentalFeatures);
    static void Add(ThreadContext *threadContext);

    ThreadConfiguration const * GetConfig() const;

public:
    static ThreadContext* GetContextForCurrentThread();
    Recycler* GetRecycler();
    Recycler * EnsureRecycler();

    ThreadContext::CollectCallBack * AddRecyclerCollectCallBack(RecyclerCollectCallBackFunction callback, void * context);
    void RemoveRecyclerCollectCallBack(ThreadContext::CollectCallBack * collectCallBack);

    void AddToPendingScriptContextCloseList(Js::ScriptContext * scriptContext);
    void RemoveFromPendingClose(Js::ScriptContext * scriptContext);
    void ClosePendingScriptContexts();

    Js::PropertyRecord const * GetPropertyName(Js::PropertyId propertyId);
    Js::PropertyRecord const * GetPropertyNameLocked(Js::PropertyId propertyId);

private:
    template <bool locked> Js::PropertyRecord const * GetPropertyNameImpl(Js::PropertyId propertyId);
public:
    void FindPropertyRecord(Js::JavascriptString *pstName, Js::PropertyRecord const ** propertyRecord);
    void FindPropertyRecord(const char16_t * propertyName, int propertyNameLength, Js::PropertyRecord const ** propertyRecord);
    const Js::PropertyRecord * FindPropertyRecord(const char16_t * propertyName, int propertyNameLength);

    JsUtil::List<const RecyclerWeakReference<Js::PropertyRecord const>*>* FindPropertyIdNoCase(Js::ScriptContext * scriptContext, const char16_t* propertyName, int propertyNameLength);
    JsUtil::List<const RecyclerWeakReference<Js::PropertyRecord const>*>* FindPropertyIdNoCase(Js::ScriptContext * scriptContext, JsUtil::CharacterBuffer<char16_t> const& propertyName);
    bool FindExistingPropertyRecord(_In_ JsUtil::CharacterBuffer<char16_t> const& propertyName, Js::CaseInvariantPropertyListWithHashCode** propertyRecord);
    void CleanNoCasePropertyMap();
    void ForceCleanPropertyMap();

    const Js::PropertyRecord *GetOrAddPropertyRecord(JsUtil::CharacterBuffer<char16_t> propertyName);
    const Js::PropertyRecord *GetOrAddPropertyRecordBind(JsUtil::CharacterBuffer<char16_t> propertyName);
    void AddBuiltInPropertyRecord(const Js::PropertyRecord *propertyRecord);

    void GetOrAddPropertyId(_In_ const char16_t* propertyName, _In_ int propertyNameLength, _Out_ Js::PropertyRecord const** propertyRecord);
    void GetOrAddPropertyId(_In_ JsUtil::CharacterBuffer<char16_t> const& propertyName, _Out_ Js::PropertyRecord const** propertyRecord);
    Js::PropertyRecord const * UncheckedAddPropertyId(JsUtil::CharacterBuffer<char16_t> const& propertyName, bool bind, bool isSymbol = false);
    Js::PropertyRecord const * UncheckedAddPropertyId(const char16_t* propertyName, int propertyNameLength, bool bind = false, bool isSymbol = false);

private:
    const Js::PropertyRecord * GetOrAddPropertyRecordImpl(JsUtil::CharacterBuffer<char16_t> propertyName, bool bind);
    void AddPropertyRecordInternal(const Js::PropertyRecord * propertyRecord);
    void BindPropertyRecord(const Js::PropertyRecord * propertyRecord);
    bool IsDirectPropertyName(const char16_t * propertyName, int propertyNameLength);

    RecyclerWeakReference<const Js::PropertyRecord> * CreatePropertyRecordWeakRef(const Js::PropertyRecord * propertyRecord);
    void AddCaseInvariantPropertyRecord(const Js::PropertyRecord * propertyRecord);

    uint scriptContextCount;

public:
    void UncheckedAddBuiltInPropertyId();

    BOOL IsNumericPropertyId(Js::PropertyId propertyId, uint32_t* value);
    bool IsActivePropertyId(Js::PropertyId pid);
    void InvalidatePropertyRecord(const Js::PropertyRecord * propertyRecord);
    Js::PropertyId GetNextPropertyId();
    Js::PropertyId GetMaxPropertyId();

    void SetThreadServiceWrapper(ThreadServiceWrapper*);
    ThreadServiceWrapper* GetThreadServiceWrapper();

    uint NewFunctionNumber();
    uint PeekNewFunctionNumber();
    uint NewSourceInfoNumber();

    void AddCodeSize(size_t newCode);
    void AddSourceSize(size_t  newCode);
    void SubCodeSize(size_t  deadCode);
    void SubSourceSize(size_t deadCode);
    size_t GetCodeSize() const;
    static size_t GetProcessCodeSize();
    size_t GetSourceSize() const;

    bool DoTryRedeferral() const;
    void TryRedeferral();
    bool DoRedeferFunctionBodies() const;
    void UpdateRedeferralState();
    uint GetRedeferralCollectionInterval() const;
    uint GetRedeferralInactiveThreshold() const;
#if DBG
    uint redeferredFunctions;
    uint recoveredBytes;
#endif

    Js::ScriptEntryExitRecord * GetScriptEntryExit() const;
    void RegisterCodeGenRecyclableData(Js::CodeGenRecyclableData *const codeGenRecyclableData);
    void UnregisterCodeGenRecyclableData(Js::CodeGenRecyclableData *const codeGenRecyclableData);
#if ENABLE_NATIVE_CODEGEN
    bool IsNativeAddressHelper(void * pCodeAddr, Js::ScriptContext* currentScriptContext);
    BOOL IsNativeAddress(void * pCodeAddr, Js::ScriptContext* currentScriptContext = nullptr);
    JsUtil::JobProcessor *GetJobProcessor();
    Js::Var * GetBailOutRegisterSaveSpace() const;
    intptr_t GetBailOutRegisterSaveSpaceAddr() const override;
#endif
    void ResetFunctionCount();
    void PushEntryExitRecord(Js::ScriptEntryExitRecord *);
    void PopEntryExitRecord(Js::ScriptEntryExitRecord *);
    uint EnterScriptStart(Js::ScriptEntryExitRecord *, bool doCleanup);
    void EnterScriptEnd(Js::ScriptEntryExitRecord *, bool doCleanup);

    void * GetTryHandlerAddrOfReturnAddr() const;
    void SetTryHandlerAddrOfReturnAddr(void * addrOfReturnAddr);

    template <bool leaveForHost>
    void LeaveScriptStart(void *);
    template <bool leaveForHost>
    void LeaveScriptEnd(void *);
    void DisposeOnLeaveScript();

    void PushInterpreterFrame(Js::InterpreterStackFrame *interpreterFrame);
    Js::InterpreterStackFrame *PopInterpreterFrame();
    Js::InterpreterStackFrame *GetLeafInterpreterFrame() const;

    Js::TempArenaAllocatorObject * GetTemporaryAllocator(const char16_t* name);
    void ReleaseTemporaryAllocator(Js::TempArenaAllocatorObject * tempAllocator);

    Js::TempGuestArenaAllocatorObject * GetTemporaryGuestAllocator(const char16_t* name);
    void ReleaseTemporaryGuestAllocator(Js::TempGuestArenaAllocatorObject * tempAllocator);

    void RegisterScriptContext(Js::ScriptContext *scriptContext);
    void UnregisterScriptContext(Js::ScriptContext *scriptContext);

    // NoScriptScope
    void SetNoScriptScope(bool noScriptScope);
    bool IsNoScriptScope() const;

    void SetPendingFinallyException(Js::JavascriptExceptionObject * exceptionObj);
    Js::JavascriptExceptionObject * GetPendingFinallyException() const;

    Js::EntryPointInfo ** RegisterEquivalentTypeCacheEntryPoint(Js::EntryPointInfo * entryPoint);
    void UnregisterEquivalentTypeCacheEntryPoint(Js::EntryPointInfo ** entryPoint);
    void RegisterProtoInlineCache(Js::InlineCache * inlineCache, Js::PropertyId propertyId);
    void RegisterStoreFieldInlineCache(Js::InlineCache * inlineCache, Js::PropertyId propertyId);
    void NotifyInlineCacheBatchUnregistered(uint count);

#if DBG
    bool IsProtoInlineCacheRegistered(const Js::InlineCache * inlineCache, Js::PropertyId propertyId);
    bool IsStoreFieldInlineCacheRegistered(const Js::InlineCache * inlineCache, Js::PropertyId propertyId);
#endif

#if ENABLE_NATIVE_CODEGEN
    Js::PropertyGuard* RegisterSharedPropertyGuard(Js::PropertyId propertyId);
    void RegisterLazyBailout(Js::PropertyId propertyId, Js::EntryPointInfo* entryPoint);
    void RegisterUniquePropertyGuard(Js::PropertyId propertyId, Js::PropertyGuard* guard);
    void RegisterUniquePropertyGuard(Js::PropertyId propertyId, RecyclerWeakReference<Js::PropertyGuard>* guardWeakRef);
    void RegisterConstructorCache(Js::PropertyId propertyId, Js::ConstructorCache* cache);
#endif

    size_t GetScriptStackLimit() const override;

    intptr_t GetThreadStackLimitAddr() const override;

#if ENABLE_NATIVE_CODEGEN && defined(ENABLE_WASM_SIMD)
    virtual intptr_t GetSimdTempAreaAddr(uint8_t tempIndex) const override;
#endif

    intptr_t GetDisableImplicitFlagsAddr() const override;
    intptr_t GetImplicitCallFlagsAddr() const override;

    ptrdiff_t GetChakraBaseAddressDifference() const override;
    ptrdiff_t GetCRTBaseAddressDifference() const override;

private:
    void RegisterInlineCache(InlineCacheListMapByPropertyId& inlineCacheMap, Js::InlineCache* inlineCache, Js::PropertyId propertyId);
    static bool IsInlineCacheRegistered(InlineCacheListMapByPropertyId& inlineCacheMap, const Js::InlineCache* inlineCache, Js::PropertyId propertyId);
    void InvalidateAndDeleteInlineCacheList(InlineCacheList *inlineCacheList);
    void CompactInlineCacheList(InlineCacheList *inlineCacheList);
    void CompactInlineCacheInvalidationLists();
    void CompactProtoInlineCaches();
    void CompactStoreFieldInlineCaches();

#if DBG
    static bool IsInlineCacheInList(const Js::InlineCache* inlineCache, const InlineCacheList* inlineCacheChain);
#endif

#if ENABLE_NATIVE_CODEGEN
    void InvalidateFixedFieldGuard(Js::PropertyGuard* guard);
    PropertyGuardEntry* EnsurePropertyGuardEntry(const Js::PropertyRecord* propertyRecord, bool& foundExistingEntry);
    void InvalidatePropertyGuardEntry(const Js::PropertyRecord* propertyRecord, PropertyGuardEntry* entry, bool isAllPropertyGuardsInvalidation);
#endif

public:
    class AutoDisableExpiration
    {
    public:
        AutoDisableExpiration(ThreadContext* threadContext);
        ~AutoDisableExpiration();

    private:
        ThreadContext* _threadContext;
        bool _oldExpirationDisabled;
    };

    void InvalidateProtoInlineCaches(Js::PropertyId propertyId);
    void InvalidateStoreFieldInlineCaches(Js::PropertyId propertyId);
    void InvalidateAllProtoInlineCaches();
#if DBG
    bool IsObjectRegisteredInProtoInlineCaches(Js::DynamicObject * object);
    bool IsObjectRegisteredInStoreFieldInlineCaches(Js::DynamicObject * object);
#endif
    bool AreAllProtoInlineCachesInvalidated();
    void InvalidateAllStoreFieldInlineCaches();
    bool AreAllStoreFieldInlineCachesInvalidated();
#if ENABLE_NATIVE_CODEGEN
    void InvalidatePropertyGuards(Js::PropertyId propertyId);
    void InvalidateAllPropertyGuards();
#endif
    void RegisterIsInstInlineCache(Js::IsInstInlineCache * inlineCache, Js::Var function);
    void UnregisterIsInstInlineCache(Js::IsInstInlineCache * inlineCache, Js::Var function);
#if DBG
    bool IsIsInstInlineCacheRegistered(Js::IsInstInlineCache * inlineCache, Js::Var function);
#endif

private:
    void InvalidateIsInstInlineCacheList(Js::IsInstInlineCache* inlineCacheList);
#if DBG
    bool IsIsInstInlineCacheInList(const Js::IsInstInlineCache* inlineCache, const Js::IsInstInlineCache* inlineCacheList);
#endif

public:
    void InvalidateIsInstInlineCachesForFunction(Js::Var function);
    void InvalidateAllIsInstInlineCaches();
    bool AreAllIsInstInlineCachesInvalidated() const;
    void ClearInlineCachesWithDeadWeakRefs();
#if ENABLE_NATIVE_CODEGEN
    void ClearInvalidatedUniqueGuards();
#endif
    void ClearInlineCaches();
    void ClearIsInstInlineCaches();
    void ClearEnumeratorCaches();
    void ClearEquivalentTypeCaches();
    void ClearScriptContextCaches();

    void RegisterTypeWithProtoPropertyCache(const Js::PropertyId propertyId, Js::Type *const type);
    void InvalidateProtoTypePropertyCaches(const Js::PropertyId propertyId);
    void InternalInvalidateProtoTypePropertyCaches(const Js::PropertyId propertyId);
    void InvalidateAllProtoTypePropertyCaches();

    bool HasUnhandledException() const;
    void SetHasUnhandledException();
    void ResetHasUnhandledException();
    void SetUnhandledExceptionObject(Js::JavascriptExceptionObject* exceptionObject);
    Js::JavascriptExceptionObject* GetUnhandledExceptionObject() const;

    // To temporarily keep throwing exception object alive (thrown but not yet caught)
    void SaveTempUncaughtException(Js::JavascriptExceptionObject* exceptionObject);
    void ClearTempUncaughtException(Js::JavascriptExceptionObject* exceptionObject);

public:
    bool HasCatchHandler() const;
    void SetHasCatchHandler(bool hasCatchHandler);

    bool IsUserCode() const;
    void SetIsUserCode(bool set);

    void QueueFreeOldEntryPointInfoIfInScript(Js::FunctionEntryPointInfo* oldEntryPointInfo);
    bool IsOldEntryPointInfo(Js::ProxyEntryPointInfo* entryPointInfo);

    static bool IsOnStack(void const *ptr);
    bool IsStackAvailable(size_t size, bool* isInterrupt = nullptr);
    bool IsStackAvailableNoThrow(size_t size = Js::Constants::MinStackDefault);
    static bool IsCurrentStackAvailable(size_t size);
    void ProbeStackNoDispose(size_t size, Js::ScriptContext *scriptContext, void * returnAddress = nullptr);
    void ProbeStack(size_t size, Js::ScriptContext *scriptContext, void * returnAddress = nullptr);
    void ProbeStack(size_t size, Js::RecyclableObject * obj, Js::ScriptContext *scriptContext);
    void ProbeStack(size_t size);
    static void ProbeCurrentStackNoDispose(size_t size, Js::ScriptContext *scriptContext);
    static void ProbeCurrentStack(size_t size, Js::ScriptContext *scriptContext);
    static void ProbeCurrentStack2(size_t size, Js::ScriptContext *scriptContext, uint32_t u1, uint32_t u2);

#if ENABLE_PROFILE_INFO
    void EnsureSourceProfileManagersByUrlMap();
    Js::SourceDynamicProfileManager* GetSourceDynamicProfileManager(_In_z_ const char16_t* url, _In_ uint hash, _Inout_ bool* addref);
    uint ReleaseSourceDynamicProfileManagers(const char16_t* url);
#endif

    void EnsureSymbolRegistrationMap();
    const Js::PropertyRecord* GetSymbolFromRegistrationMap(const char16_t* stringKey, charcount_t stringLength);
    const Js::PropertyRecord* AddSymbolToRegistrationMap(const char16_t* stringKey, charcount_t stringLength);

    void ClearPendingSOError();
    void ClearPendingOOMError();
    Js::JavascriptExceptionObject *GetPendingSOErrorObject();
    Js::JavascriptExceptionObject *GetPendingOOMErrorObject();
    Js::JavascriptExceptionObject *GetPendingTerminatedErrorObject();
    Js::JavascriptExceptionObject* GetRecordedException();

    bool GetPropagateException() const;
    void SetHasThrownPendingException();
    bool * GetHasBailedOutBitPtr();
    void SetHasBailedOutBitPtr(bool *setValue);
    void SetRecordedException(Js::JavascriptExceptionObject* exceptionObject, bool propagateToDebugger = false);

    Js::ImplicitCallFlags * GetAddressOfImplicitCallFlags();
    DisableImplicitFlags * GetAddressOfDisableImplicitFlags();
    Js::ImplicitCallFlags GetImplicitCallFlags() const;
    void SetImplicitCallFlags(Js::ImplicitCallFlags flags);
    void ClearImplicitCallFlags();
    void ClearImplicitCallFlags(Js::ImplicitCallFlags flags);
    void AddImplicitCallFlags(Js::ImplicitCallFlags flags);
    void CheckAndResetImplicitCallAccessorFlag();

    Js::Var ExecuteImplicitCall(Js::RecyclableObject *function, Js::ImplicitCallFlags flags, std::function<Js::Var()> implicitCall);
    bool HasNoSideEffect(Js::RecyclableObject * function) const;
    bool HasNoSideEffect(Js::RecyclableObject * function, Js::FunctionInfo::Attributes attr) const;
    bool RecordImplicitException();
    DisableImplicitFlags GetDisableImplicitFlags() const;
    void SetDisableImplicitFlags(DisableImplicitFlags flags);
    bool IsDisableImplicitCall() const;
    bool IsDisableImplicitException() const;
    void DisableImplicitCall();
    void ClearDisableImplicitFlags();

    uint GetRandomNumber() override;
    bool DoSpecialMarkOnScanStack() override;
    void OnScanStackCallback(void ** stackTop, size_t byteCount, void ** registers, size_t registersByteCount) override;

    void PostSweepRedeferralCallBack() override;

    // DefaultCollectWrapper
    void PreCollectionCallBack(CollectionFlags flags) override;
    void PreSweepCallback() override;
    void PreRescanMarkCallback() override;
    void WaitCollectionCallBack() override;
    void PostCollectionCallBack() override;
    BOOL ExecuteRecyclerCollectionFunction(Recycler * recycler, CollectionFunction function, CollectionFlags flags) override;
    void DisposeObjects(Recycler * recycler) override;
    void PreDisposeObjectsCallBack() override;

    void DoExpirableCollectModeStackWalk();

    typedef DList<ExpirableObject*, ArenaAllocator> ExpirableObjectList;
    ExpirableObjectList* expirableObjectList;
    ExpirableObjectList* expirableObjectDisposeList;
    int numExpirableObjects;
    int expirableCollectModeGcCount;
    bool disableExpiration;
    bool callDispose;

    bool InExpirableCollectMode();
    void TryEnterExpirableCollectMode();
    void TryExitExpirableCollectMode();
    void RegisterExpirableObject(ExpirableObject* object);
    void UnregisterExpirableObject(ExpirableObject* object);

    void * GetDynamicObjectEnumeratorCache(Js::DynamicType const * dynamicType);
    void AddDynamicObjectEnumeratorCache(Js::DynamicType const * dynamicType, void * cache);
public:
    bool IsScriptActive() const;
    void SetIsScriptActive(bool isActive);
    bool IsExecutionDisabled() const;
    bool TestThreadContextFlag(ThreadContextFlags threadContextFlag) const;
    void SetThreadContextFlag(ThreadContextFlags threadContextFlag);

    void SetForceOneIdleCollection();

    bool IsInThreadServiceCallback() const;

    const NativeLibraryEntryRecord::Entry* PeekNativeLibraryEntry() const;
    void PushNativeLibraryEntry(_In_ NativeLibraryEntryRecord::Entry* entry);
    void PopNativeLibraryEntry();

    bool IsProfilingUserCode() const;
    void SetIsProfilingUserCode(bool value);

#if DBG_DUMP
    uint scriptSiteCount;
#endif

    uint bailOutByteCodeLocationCount;
    //
    // Regex helpers
    //
    UnifiedRegex::StandardChars<uint8_t>* GetStandardChars(uint8_t* dummy);
    UnifiedRegex::StandardChars<char16_t>* GetStandardChars(char16_t* dummy);

    bool IsOptimizedForManyInstances() const;
    void OptimizeForManyInstances(bool optimizeForManyInstances);

#if ENABLE_NATIVE_CODEGEN
    bool IsBgJitEnabled() const;
    void EnableBgJit(bool enableBgJit);
#endif

    void SetJSRTRuntime(bool isJsrtRuntime);

private:
    BOOL ExecuteRecyclerCollectionFunctionCommon(Recycler * recycler, CollectionFunction function, CollectionFlags flags);
    void InitializePropertyMaps();
    void CreateNoCasePropertyMap();

    void CollectionCallBack(RecyclerCollectCallBackFlags flags);

    // Cache used by HostDispatch::GetBuiltInOperationFromEntryPoint
private:
    JsUtil::BaseDictionary<Js::JavascriptMethod, uint, ArenaAllocator, PowerOf2SizePolicy> entryPointToBuiltInOperationIdCache;

public:
    void SetNoJsReentrancy(bool val);
    bool GetNoJsReentrancy() const;
    void AssertJsReentrancy();

    void CheckAndResetReentrancySafeOrHandled();
    void SetReentrancySafeOrHandled(bool val);
    bool GetReentrancySafeOrHandled() const;
    void SetIsInReentrancySafeRegion(bool val);
    bool GetIsInReentrancySafeRegion() const;

    bool IsEntryPointToBuiltInOperationIdCacheInitialized() const;
    bool GetBuiltInOperationIdFromEntryPoint(Js::JavascriptMethod entryPoint, uint * id) const;
    void SetBuiltInOperationIdForEntryPoint(Js::JavascriptMethod entryPoint, uint id);
    void ResetEntryPointToBuiltInOperationIdCache();

    uint8_t LoopDepth() const;
    void SetLoopDepth(uint8_t loopDepth);
    void IncrementLoopDepth();
    void DecrementLoopDepth();
};
