#pragma once
#include "Core/FinalizableObject.h"

namespace Memory {
class DummyVTableObject : public FinalizableObject {
public:
    virtual void Finalize(bool isShutdown) final {}

    virtual void Dispose(bool isShutdown) final {}

    virtual void Mark(Recycler *recycler) final {}

    virtual void Trace(IRecyclerHeapMarkingContext *markingContext) final {}
};
} // namespace Memory
