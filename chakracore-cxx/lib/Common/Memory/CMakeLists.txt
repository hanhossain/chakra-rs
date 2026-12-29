set (CCM_SOURCE_FILES ${CCM_SOURCE_FILES}
    Allocator.cpp
    AllocationPolicyManager.cpp
    Arena/ArenaAllocator.cpp
    Arena/ArenaAllocatorBase.cpp
    Arena/ArenaMemoryBlock.cpp
    Arena/ArenaData.cpp
    Arena/CacheAllocator.cpp
    Arena/InlineCacheAllocator.cpp
    Arena/InlineCacheFreeListPolicy.cpp
    Arena/InPlaceFreeListPolicy.cpp
    Arena/JitArenaAllocator.cpp
    Arena/StandAloneFreeListPolicy.cpp
    AutoBooleanToggle.cpp
    CustomHeap.cpp
    DefaultRecyclerCollectionWrapper.cpp
    FfiRecycler.cpp
    ForcedMemoryConstraints.cpp
    HeapAllocator.cpp
    HeapBlock.cpp
    HeapBlockMap.cpp
    HeapBucket.cpp
    HeapInfo.cpp
    HeapInfoManager.cpp
    HeapPageAllocator.cpp
    IdleDecommitPageAllocator.cpp
    LargeHeapBlock.cpp
    LargeHeapBucket.cpp
        MarkContext.cpp
    PageAllocatorBase.cpp
    PageAllocatorBaseCommon.cpp
    PagePool.cpp
    PageSegmentBase.cpp
    Recycler.cpp
    RecyclerHeapObjectInfo.cpp
    RecyclerHeuristic.cpp
    RecyclerObjectGraphDumper.cpp
    RecyclerPageAllocator.cpp
    RecyclerSweep.cpp
    RecyclerSweepManager.cpp
    RecyclerWriteBarrierManager.cpp
    SegmentBase.cpp
    SmallFinalizableHeapBlock.cpp
    SmallFinalizableHeapBucket.cpp
    SmallHeapBlockAllocator.cpp
    SmallLeafHeapBlock.cpp
    SmallLeafHeapBucket.cpp
    SmallNormalHeapBlock.cpp
    SmallNormalHeapBucket.cpp
    VirtualAllocWrapper.cpp
    Verifier.cpp
    )

if(CC_TARGETS_AMD64)
    set (CCM_SOURCE_FILES ${CCM_SOURCE_FILES}
        amd64/XDataAllocator.cpp
        amd64/amd64_SAVE_REGISTERS.S
    )
elseif(CC_TARGETS_ARM64)
    set (CCM_SOURCE_FILES ${CCM_SOURCE_FILES}
        arm64/XDataAllocator.cpp
        arm64/arm64_SAVE_REGISTERS.S
    )
endif()

add_library (Chakra.Common.Memory OBJECT
    ${CCM_SOURCE_FILES}
    )

target_include_directories (Chakra.Common.Memory PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CHAKRACORE_SOURCE_DIR}/pal/inc
    ${CHAKRACORE_SOURCE_DIR}/pal/inc/rt
    ${CHAKRACORE_SOURCE_DIR}/lib/JITIDL
    ${CHAKRACORE_SOURCE_DIR}/lib/Common
    ${CHAKRACORE_SOURCE_DIR}/lib/Common/Interface/include
    ${CHAKRACORE_SOURCE_DIR}/lib/Common/PlatformAgnostic/include
    ${CHAKRACORE_SOURCE_DIR}/lib/Parser
)

target_compile_definitions(Chakra.Common.Memory PUBLIC
    PAL_STDCPP_COMPAT
)

target_precompile_headers(Chakra.Common.Memory PUBLIC CommonMemoryPch.h)
