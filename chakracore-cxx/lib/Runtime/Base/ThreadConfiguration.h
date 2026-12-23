#pragma once

class ThreadConfiguration
{
public:
    ThreadConfiguration(bool enableExperimentalFeatures);

#define DEFINE_FLAG(threadFlag, globalFlag) \
    public: \
        bool threadFlag() const; \
    \
    private: \
        bool m_##globalFlag;
#define FLAG(threadFlag, globalFlag) DEFINE_FLAG(threadFlag, globalFlag)
#define FLAG_RELEASE(threadFlag, globalFlag) DEFINE_FLAG(threadFlag, globalFlag)
#include "ThreadConfigFlagsList.h"
#undef FLAG_RELEASE
#undef FLAG
#undef DEFINE_FLAG

private:
    void CopyGlobalFlags();
    void EnableExperimentalFeatures() {
    // If a ES6 flag is disabled using compile flag don't enable it
    // TODO (hanhossain): ConfigFlagsList start
    // TODO (hanhossain): remove default values start
    #ifndef DEFAULT_CONFIG_BgJitDelay
    #if _M_ARM
    #define DEFAULT_CONFIG_BgJitDelay           (70)
    #else
    #define DEFAULT_CONFIG_BgJitDelay           (30)
    #endif
    #endif // DEFAULT_CONFIG_BgJitDelay
    #define DEFAULT_CONFIG_AsmJs                (true)

    #define DEFAULT_CONFIG_Wasm               (true)
    #define DEFAULT_CONFIG_WasmI64            (false)
    #if ENABLE_FAST_ARRAYBUFFER
        #define DEFAULT_CONFIG_WasmFastArray    (true)
    #else
        #define DEFAULT_CONFIG_WasmFastArray    (false)
    #endif
    #define DEFAULT_CONFIG_WasmSharedArrayVirtualBuffer (true)
    #define DEFAULT_CONFIG_WasmCheckVersion     (true)
    #define DEFAULT_CONFIG_WasmAssignModuleID   (false)
    #define DEFAULT_CONFIG_WasmMathExFilter     (false)
    #define DEFAULT_CONFIG_WasmIgnoreResponse   (false)
    #define DEFAULT_CONFIG_WasmMaxTableSize     (10000000)
    #define DEFAULT_CONFIG_WasmThreads          (false)
    #define DEFAULT_CONFIG_WasmMultiValue       (false)
    #define DEFAULT_CONFIG_WasmSignExtends      (true)
    #define DEFAULT_CONFIG_WasmNontrapping      (true)
    #define DEFAULT_CONFIG_Prejit               (false)
    #define DEFAULT_CONFIG_ParserStateCache     (true)
    #define DEFAULT_CONFIG_CompressParserStateCache (false)
    #define DEFAULT_CONFIG_DeferTopLevelTillFirstCall (true)
    #define DEFAULT_CONFIG_DirectCallTelemetryStats (false)
    #define DEFAULT_CONFIG_errorStackTrace      (true)
    #define DEFAULT_CONFIG_FastLineColumnCalculation (true)
    #define DEFAULT_CONFIG_PrintLineColumnInfo (false)
    #define DEFAULT_CONFIG_ForceDecommitOnCollect (false)
    #define DEFAULT_CONFIG_ForceDeferParse      (false)
    #define DEFAULT_CONFIG_NoDeferParse         (false)
    #define DEFAULT_CONFIG_ForceDynamicProfile  (false)
    #define DEFAULT_CONFIG_ForceExpireOnNonCacheCollect (false)
    #define DEFAULT_CONFIG_ForceFastPath        (false)
    #define DEFAULT_CONFIG_ForceJITLoopBody     (false)
    #define DEFAULT_CONFIG_ForceStaticInterpreterThunk (false)
    #define DEFAULT_CONFIG_ForceCleanPropertyOnCollect (false)
    #define DEFAULT_CONFIG_ForceCleanCacheOnCollect (false)
    #define DEFAULT_CONFIG_ForceGCAfterJSONParse (false)
    #define DEFAULT_CONFIG_ForceSerialized      (false)
    #define DEFAULT_CONFIG_ForceES5Array        (false)
    #define DEFAULT_CONFIG_ForceAsmJsLinkFail   (false)
    #define DEFAULT_CONFIG_StrongArraySort      (false)
    #define DEFAULT_CONFIG_DumpCommentsFromReferencedFiles (false)
    #define DEFAULT_CONFIG_ExtendedErrorStackForTestHost (false)
    #define DEFAULT_CONFIG_ForceSplitScope      (false)
    #define DEFAULT_CONFIG_DelayFullJITSmallFunc (0)
    #define DEFAULT_CONFIG_EnableFatalErrorOnOOM (true)
    #define DEFAULT_CONFIG_RedeferralCap         (3)

    //Following determines inline thresholds
    #define DEFAULT_CONFIG_InlineThreshold      (35)            //Default start
    #define DEFAULT_CONFIG_AggressiveInlineThreshold  (80)      //Limit for aggressive inlining.
    #define DEFAULT_CONFIG_InlineThresholdAdjustCountInLargeFunction  (20)
    #define DEFAULT_CONFIG_InlineThresholdAdjustCountInMediumSizedFunction  (6)
    #define DEFAULT_CONFIG_InlineThresholdAdjustCountInSmallFunction  (10)
    #define DEFAULT_CONFIG_AsmJsInlineAdjust (35)                // wasm functions are cheaper to inline, so worth being more aggressive
    #define DEFAULT_CONFIG_OutsideLoopInlineThreshold (16)      //Threshold to inline outside loops
    #define DEFAULT_CONFIG_LeafInlineThreshold  (60)            //Inlinee threshold for function which is leaf (irrespective of it has loops or not)
    #define DEFAULT_CONFIG_LoopInlineThreshold  (25)            //Inlinee threshold for function with loops
    #define DEFAULT_CONFIG_PolymorphicInlineThreshold  (35)     //Polymorphic inline threshold
    #define DEFAULT_CONFIG_InlineCountMax       (1200)          //Max sum of bytecodes of inlinees inlined into a function (excluding built-ins)
    #define DEFAULT_CONFIG_InlineCountMaxInLoopBodies (500)     // Max sum of bytecodes of inlinees that can be inlined into a jitted loop body (excluding built-ins)
    #define DEFAULT_CONFIG_AggressiveInlineCountMax       (8000)          //Max sum of bytecodes of inlinees inlined into a function (excluding built-ins) when inlined aggressively
    #define DEFAULT_CONFIG_MaxFuncInlineDepth   (2)             //Maximum number of times a function can be inlined within a top function
    #define DEFAULT_CONFIG_MaxNumberOfInlineesWithLoop   (40) //Inlinee with a loop is controlled by LoopInlineThreshold, though we don't want to inline lot of inlinees with loop, this ensures a limit.
    #define DEFAULT_CONFIG_ConstantArgumentInlineThreshold   (157)      // Bytecode threshold for functions with constant arguments which are used for branching
    #define DEFAULT_CONFIG_RecursiveInlineThreshold     (2000)      // Bytecode threshold recursive call at a call site
    #define DEFAULT_CONFIG_RecursiveInlineDepthMax      (8)      // Maximum inline depth for recursive calls
    #define DEFAULT_CONFIG_RecursiveInlineDepthMin      (2)      // Minimum inline depth for recursive call
    #define DEFAULT_CONFIG_InlineInLoopBodyScaleDownFactor    (4)

    #define DEFAULT_CONFIG_HighPrecisionDate    (false)
    #define DEFAULT_CONFIG_ForceOldDateAPI      (false)
    #define DEFAULT_CONFIG_Loop                 (1)
    #define DEFAULT_CONFIG_ForceDiagnosticsMode (false)
    #define DEFAULT_CONFIG_EnableContinueAfterExceptionWrappersForHelpers  (true)
    #define DEFAULT_CONFIG_EnableContinueAfterExceptionWrappersForBuiltIns  (true)
    #define DEFAULT_CONFIG_EnableFunctionSourceReportForHeapEnum (true)
    #define DEFAULT_CONFIG_LoopInterpretCount   (150)
    #define DEFAULT_CONFIG_LoopProfileIterations (25)
    #define DEFAULT_CONFIG_JitLoopBodyHotLoopThreshold (20000)
    #define DEFAULT_CONFIG_LoopBodySizeThresholdToDisableOpts (255)

    #define DEFAULT_CONFIG_MaxJitThreadCount        (2)
    #define DEFAULT_CONFIG_ForceMaxJitThreadCount   (false)

    #define DEFAULT_CONFIG_MitigateSpectre (true)

    #define DEFAULT_CONFIG_AddMaskingBlocks (true)

    #define DEFAULT_CONFIG_PoisonVarArrayLoad (true)
    #define DEFAULT_CONFIG_PoisonIntArrayLoad (true)
    #define DEFAULT_CONFIG_PoisonFloatArrayLoad (true)
    #define DEFAULT_CONFIG_PoisonTypedArrayLoad (true)
    #define DEFAULT_CONFIG_PoisonStringLoad (true)
    #define DEFAULT_CONFIG_PoisonObjectsForLoads (true)

    #define DEFAULT_CONFIG_PoisonVarArrayStore (true)
    #define DEFAULT_CONFIG_PoisonIntArrayStore (true)
    #define DEFAULT_CONFIG_PoisonFloatArrayStore (true)
    #define DEFAULT_CONFIG_PoisonTypedArrayStore (true)
    #define DEFAULT_CONFIG_PoisonStringStore (true)
    #define DEFAULT_CONFIG_PoisonObjectsForStores (true)

    #define DEFAULT_CONFIG_PageHeap             ((Js::Number) PageHeapMode::PageHeapModeOff)
    #define DEFAULT_CONFIG_PageHeapAllocStack   (false)

    #define DEFAULT_CONFIG_MaxCodeFill          (500)
    #define DEFAULT_CONFIG_ProfileBasedSpeculationCap (1600)
    #define DEFAULT_CONFIG_ForceStrictMode      (false)
    #define DEFAULT_CONFIG_ExpirableCollectionGCCount (5)  // Number of GCs during which entry point profiling occurs
    #define DEFAULT_CONFIG_ExpirableCollectionTriggerThreshold (50)  // Threshold at which Entry Point Collection is triggered
    #define DEFAULT_CONFIG_RegexDebug           (false)
    #define DEFAULT_CONFIG_RegexOptimize        (true)
    #define DEFAULT_CONFIG_GoptCleanupThreshold  (25)
    #define DEFAULT_CONFIG_AsmGoptCleanupThreshold  (500)

    #define DEFAULT_CONFIG_DeferParseThreshold             (4 * 1024) // Unit is number of characters
    #define DEFAULT_CONFIG_ProfileBasedDeferParseThreshold (100)      // Unit is number of characters

    #define DEFAULT_CONFIG_ProfileBasedSpeculativeJit (true)
    #define DEFAULT_CONFIG_WininetProfileCache        (true)
    #define DEFAULT_CONFIG_MinProfileCacheSize        (5)   // Minimum number of functions before profile is saved.
    #define DEFAULT_CONFIG_ProfileDifferencePercent   (15)  // If 15% of the functions have different profile we will trigger a save.

    #define DEFAULT_CONFIG_Intl                    (true)
    #define DEFAULT_CONFIG_IntlBuiltIns            (true)
    #define DEFAULT_CONFIG_IntlPlatform            (false) // Makes the EngineExtension.Intl object visible to user code as Intl.platform, meant for testing

    #define DEFAULT_CONFIG_JsBuiltIn             (true)
    #define DEFAULT_CONFIG_JitRepro                (false)
    #define DEFAULT_CONFIG_LdChakraLib             (false)
    #define DEFAULT_CONFIG_TestChakraLib           (false)
    #define DEFAULT_CONFIG_EntryPointInfoRpcData   (false)

    // ES6 DEFAULT BEHAVIOR
    #define DEFAULT_CONFIG_ES6                     (true)  // master flag to gate all P0-spec-test compliant ES6 features

    //CollectGarbage is legacy IE specific global function disabled in Microsoft Edge.
    #define DEFAULT_CONFIG_CollectGarbage          (false)

    // ES6 sub-feature gate - to enable-disable ES6 sub-feature when ES6 flag is enabled
    #define DEFAULT_CONFIG_ES6DateParseFix         (true)
    #define DEFAULT_CONFIG_ES6FunctionNameFull     (true)
    #define DEFAULT_CONFIG_ES6Generators           (true)
    #define DEFAULT_CONFIG_ES6IsConcatSpreadable   (true)
    #define DEFAULT_CONFIG_ES6Math                 (true)
    #ifdef COMPILE_DISABLE_ES6Module
        // If ES6Module needs to be disabled by compile flag, DEFAULT_CONFIG_ES6Module should be false
        #define DEFAULT_CONFIG_ES6Module               (false)
    #else
        #define DEFAULT_CONFIG_ES6Module               (true)
    #endif
    #define DEFAULT_CONFIG_ES6Object               (true)
    #define DEFAULT_CONFIG_ES6Number               (true)
    #define DEFAULT_CONFIG_ES6ObjectLiterals       (true)
    #define DEFAULT_CONFIG_ES6Proxy                (true)
    #define DEFAULT_CONFIG_ES6Rest                 (true)
    #define DEFAULT_CONFIG_ES6Spread               (true)
    #define DEFAULT_CONFIG_ES6String               (true)
    #define DEFAULT_CONFIG_ES6StringPrototypeFixes (true)
    #define DEFAULT_CONFIG_ES2018ObjectRestSpread  (true)

    #ifndef DEFAULT_CONFIG_ES6PrototypeChain
    #ifdef COMPILE_DISABLE_ES6PrototypeChain
        // If ES6PrototypeChain needs to be disabled by compile flag, DEFAULT_CONFIG_ES6PrototypeChain should be false
        #define DEFAULT_CONFIG_ES6PrototypeChain       (false)
    #else
        #define DEFAULT_CONFIG_ES6PrototypeChain       (true)
    #endif
    #endif

    #define DEFAULT_CONFIG_ES6ToPrimitive          (true)
    #define DEFAULT_CONFIG_ES6ToLength             (true)
    #define DEFAULT_CONFIG_ES6ToStringTag          (true)
    #define DEFAULT_CONFIG_ES6Unicode              (true)
    #define DEFAULT_CONFIG_ES6UnicodeVerbose       (true)
    #define DEFAULT_CONFIG_ES6Unscopables          (true)
    #define DEFAULT_CONFIG_ES6RegExSticky          (true)
    #define DEFAULT_CONFIG_ES2018RegExDotAll       (true)
    #define DEFAULT_CONFIG_ESBigInt                (false)
    #define DEFAULT_CONFIG_ESNumericSeparator      (true)
    #define DEFAULT_CONFIG_ESHashbang              (true)
    #define DEFAULT_CONFIG_ESSymbolDescription     (true)
    #define DEFAULT_CONFIG_ESArrayFindFromLast     (true)
    #define DEFAULT_CONFIG_ESPromiseAny            (true)
    #define DEFAULT_CONFIG_ESNullishCoalescingOperator (true)
    #define DEFAULT_CONFIG_ESGlobalThis            (true)

    // Jitting generator functions is not functional on ARM
    // Also still contains significant bugs on x86/x64 hence disabled
    #ifdef _M_ARM32_OR_ARM64
        #define DEFAULT_CONFIG_JitES6Generators            (false)
    #else
        #define DEFAULT_CONFIG_JitES6Generators            (false)
    #endif

    #ifdef COMPILE_DISABLE_ES6RegExPrototypeProperties
        // If ES6RegExPrototypeProperties needs to be disabled by compile flag, DEFAULT_CONFIG_ES6RegExPrototypeProperties should be false
        #define DEFAULT_CONFIG_ES6RegExPrototypeProperties (false)
    #else
        #define DEFAULT_CONFIG_ES6RegExPrototypeProperties (false)
    #endif
    #ifdef COMPILE_DISABLE_ES6RegExSymbols
        // If ES6RegExSymbols needs to be disabled by compile flag, DEFAULT_CONFIG_ES6RegExSymbols should be false
        #define DEFAULT_CONFIG_ES6RegExSymbols         (false)
    #else
        #define DEFAULT_CONFIG_ES6RegExSymbols         (false)
    #endif
    #define DEFAULT_CONFIG_ES7AsyncAwait           (true)
    #define DEFAULT_CONFIG_ES7ExponentionOperator  (true)
    #define DEFAULT_CONFIG_ES7TrailingComma        (true)
    #define DEFAULT_CONFIG_ES7ValuesEntries        (true)
    #define DEFAULT_CONFIG_ESObjectGetOwnPropertyDescriptors (true)
    #define DEFAULT_CONFIG_ESDynamicImport         (true)
    #define DEFAULT_CONFIG_ESImportMeta            (true)
    #define DEFAULT_CONFIG_ESExportNsAs            (true)
    #define DEFAULT_CONFIG_ES2018AsyncIteration    (true)
    #define DEFAULT_CONFIG_ESTopLevelAwait         (true)

    #define DEFAULT_CONFIG_ESSharedArrayBuffer     (false)

    #define DEFAULT_CONFIG_ES6Verbose              (false)
    #define DEFAULT_CONFIG_ES6All                  (false)
    // ES6 DEFAULT BEHAVIOR

    #define DEFAULT_CONFIG_ForcePostLowerGlobOptInstrString (false)
    #define DEFAULT_CONFIG_EnumerateSpecialPropertiesInDebugger (true)

    #define DEFAULT_CONFIG_JitQueueThreshold      (6)

    #define DEFAULT_CONFIG_FullJitRequeueThreshold (25)     // Minimum number of times a function needs to be executed before it is re-added to the jit queue

    #define DEFAULT_CONFIG_MinTemplatizedJitRunCount      (100)     // Minimum number of times a function needs to be interpreted before it is jitted
    #define DEFAULT_CONFIG_MinAsmJsInterpreterRunCount      (10)     // Minimum number of times a function needs to be Asm interpreted before it is jitted
    #define DEFAULT_CONFIG_MaxTemplatizedJitRunCount      (-1)     // Maximum number of times a function can be TJ before it is jitted
    #define DEFAULT_CONFIG_MaxAsmJsInterpreterRunCount      (-1)     // Maximum number of times a function can be Asm interpreted before it is jitted

    // Note: The following defaults only apply when the NewSimpleJit is on. The defaults for when it's off are computed in
    // ConfigFlagsTable::TranslateFlagConfiguration.
    #define DEFAULT_CONFIG_AutoProfilingInterpreter0Limit (12)
    #define DEFAULT_CONFIG_ProfilingInterpreter0Limit (4)
    #define DEFAULT_CONFIG_AutoProfilingInterpreter1Limit (0)
    #define DEFAULT_CONFIG_SimpleJitLimit (132)
    #define DEFAULT_CONFIG_ProfilingInterpreter1Limit (12)

    // These are used to compute the above defaults for when NewSimpleJit is off
    #define DEFAULT_CONFIG_AutoProfilingInterpreterLimit_OldSimpleJit (80)
    #define DEFAULT_CONFIG_SimpleJitLimit_OldSimpleJit (25)

    #define DEFAULT_CONFIG_MinProfileIterations (16)
    #define DEFAULT_CONFIG_MinProfileIterations_OldSimpleJit (25)
    #define DEFAULT_CONFIG_MinSimpleJitIterations (16)

    #define DEFAULT_CONFIG_MaxLinearIntCaseCount     (3)       // Maximum number of cases (in switch statement) for which instructions can be generated linearly.
    #define DEFAULT_CONFIG_MinSwitchJumpTableSize   (9)     // Minimum number of case target entries in the jump table(this may also include values that are missing in the consecutive set of integer case arms)
    #define DEFAULT_CONFIG_MaxLinearStringCaseCount (4)     // Maximum number of String cases (in switch statement) for which instructions can be generated linearly.

    #define DEFAULT_CONFIG_MinBailOutsBeforeRejit 2         // Minimum number of bailouts for a single bailout record after which a rejit is considered

    #define DEFAULT_CONFIG_Sse                  (-1)

    #define DEFAULT_CONFIG_BigDictionaryTypeHandlerThreshold (0xffff)
    #define DEFAULT_CONFIG_ForceStringKeyedSimpleDictionaryTypeHandler (false)
    #define DEFAULT_CONFIG_PrimeRecycler     (false)
    #define DEFAULT_CONFIG_DisableRentalThreading (false)
    #define DEFAULT_CONFIG_PerfHintLevel (1)
    #define DEFAULT_CONFIG_OOPJITMissingOpts (false)
    #define DEFAULT_CONFIG_ForceJITCFGCheck (false)
    #define DEFAULT_CONFIG_UseJITTrampoline (true)

    #define DEFAULT_CONFIG_RichTraceFormat              (false)

    #define DEFAULT_CONFIG_InjectPartiallyInitializedInterpreterFrameError (0)
    #define DEFAULT_CONFIG_InjectPartiallyInitializedInterpreterFrameErrorType (0)

    #define DEFAULT_CONFIG_DeferLoadingAvailableSource  (false)

    #define DEFAULT_CONFIG_InduceCodeGenFailure (30) // When -InduceCodeGenFailure is passed in, 30% of JIT allocations will fail

    #define DEFAULT_CONFIG_SkipSplitWhenResultIgnored (false)

    #define DEFAULT_CONFIG_MinMemOpCount (16U)

    #if ENABLE_COPYONACCESS_ARRAY
    #define DEFAULT_CONFIG_MaxCopyOnAccessArrayLength (32U)
    #define DEFAULT_CONFIG_MinCopyOnAccessArrayLength (5U)
    #define DEFAULT_CONFIG_CopyOnAccessArraySegmentCacheSize (16U)
    #endif

    #define TraceLevel_Error        (1)
    #define TraceLevel_Warning      (2)
    #define TraceLevel_Info         (3)

    #define TEMP_ENABLE_FLAG_FOR_APPX_BETA_ONLY 1

    #define INMEMORY_CACHE_MAX_URL                    (5)             // This is the max number of URLs that the in-memory profile cache can hold.
    #define INMEMORY_CACHE_MAX_PROFILE_MANAGER        (50)            // This is the max number of dynamic scripts that the in-memory profile cache can have

    #ifdef SUPPORT_INTRUSIVE_TESTTRACES
    #define INTRUSIVE_TESTTRACE_PolymorphicInlineCache (1)
    #endif

    // TODO (hanhossain): remove default values end

    #ifndef COMPILE_DISABLE_ESDynamicImport
    #define COMPILE_DISABLE_ESDynamicImport 0
    #endif
    m_ESDynamicImport= COMPILE_DISABLE_ESDynamicImport? false : true;

    #ifndef COMPILE_DISABLE_ES6RegExPrototypeProperties
        #define COMPILE_DISABLE_ES6RegExPrototypeProperties 0
    #endif
    m_ES6RegExPrototypeProperties= COMPILE_DISABLE_ES6RegExPrototypeProperties? false : true;

    #ifndef COMPILE_DISABLE_ES6RegExSymbols
        #define COMPILE_DISABLE_ES6RegExSymbols 0
    #endif
    m_ES6RegExSymbols= COMPILE_DISABLE_ES6RegExSymbols? false : true;

    #ifndef COMPILE_DISABLE_ESSharedArrayBuffer
        #define COMPILE_DISABLE_ESSharedArrayBuffer 0
    #endif
    m_ESSharedArrayBuffer= COMPILE_DISABLE_ESSharedArrayBuffer? false : true;

    // TODO (hanhossain): ConfigFlagsList end
}

    void ResetExperimentalFeaturesFromConfig();
};