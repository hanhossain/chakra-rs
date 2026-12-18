#pragma once

namespace Memory {
// ObjectInfoBits is unsigned short, but only the lower byte is stored as the object attribute
// The upper bits are used to pass other information about allocation (e.g. NoDisposeBit)
//
enum ObjectInfoBits : unsigned short {
    // Bits that are actually stored in ObjectInfo

    NoBit = 0x00, // assume an allocation is not leaf unless LeafBit is specified.
    FinalizeBit = 0x80, // Indicates that the object has a finalizer
    PendingDisposeBit = 0x40, // Indicates that the object is pending dispose
    LeafBit = 0x20, // Indicates that the object is a leaf-object (objects without this bit need to be scanned)
    TrackBit = 0x10, // Indicates that the object is a TrackableObject, but has also been overloaded to mean traced for
                     // RecyclerVisitedHostHeap objects
    ImplicitRootBit = 0x08,
    NewTrackBit = 0x04, // Tracked object is newly allocated and hasn't been process by concurrent GC
    MemoryProfilerOldObjectBit = 0x02,
    EnumClass_1_Bit = 0x01, // This can be extended to add more enumerable classes (if we still have bits left)

    // Mask for above bits
    StoredObjectInfoBitMask = 0xFF,

    // Bits that implied by the block type, and thus don't need to be stored (for small blocks)
    // Note, LeafBit is used in finalizable blocks, thus is not always implied by the block type
    // GC-TODO: FinalizeBit doesn't need to be stored since we have separate bucket for them.
    // We can move it the upper byte.

    WithBarrierBit = 0x0100,

    // Mask for above bits
    InternalObjectInfoBitMask = 0x03FF,

    // Bits that only affect allocation behavior, not mark/sweep/etc

    ClientTrackedBit = 0x0400, // This allocation is client tracked
    TraceBit = 0x0800,

// Additional definitions based on above

#ifdef RECYCLER_STATS
    NewFinalizeBit = NewTrackBit, // Use to detect if the background thread has counted the finalizable object in stats
#else
    NewFinalizeBit = 0x00,
#endif

    FinalizableWithBarrierBit = WithBarrierBit | FinalizeBit,

    // Allocation bits
    FinalizableLeafBits = NewFinalizeBit | FinalizeBit | LeafBit,
    FinalizableObjectBits = NewFinalizeBit | FinalizeBit,
    FinalizableWithBarrierObjectBits = NewFinalizeBit | FinalizableWithBarrierBit,
    ClientFinalizableObjectBits = NewFinalizeBit | ClientTrackedBit | FinalizeBit,

    ClientTrackableLeafBits = NewTrackBit | ClientTrackedBit | TrackBit | FinalizeBit | LeafBit,
    ClientTrackableObjectBits = NewTrackBit | ClientTrackedBit | TrackBit | FinalizeBit,

    ClientTrackableObjectWithBarrierBits = ClientTrackableObjectBits | WithBarrierBit,
    ClientFinalizableObjectWithBarrierBits = ClientFinalizableObjectBits | WithBarrierBit,

    WeakReferenceEntryBits = LeafBit,

    ImplicitRootLeafBits = LeafBit | ImplicitRootBit,

    // Pending dispose objects should have LeafBit set and no others
    PendingDisposeObjectBits = PendingDisposeBit | LeafBit,

    GetBlockTypeBitMask = FinalizeBit | LeafBit | WithBarrierBit,

    CollectionBitMask = LeafBit | FinalizeBit | TrackBit | NewTrackBit, // Bits relevant to collection

    EnumClassMask = EnumClass_1_Bit,
};
} // namespace Memory
