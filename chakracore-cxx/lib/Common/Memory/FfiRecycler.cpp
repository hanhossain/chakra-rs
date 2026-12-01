#include "FfiRecycler.h"

#include "Recycler.h"
namespace Memory {
FfiRecycler::FfiRecycler(Recycler *recycler) : recycler_(recycler) {}

void FfiRecycler::ClearObjectBeforeCollectCallbacks() const { recycler_->ClearObjectBeforeCollectCallbacks(); }
} // namespace Memory
