//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "RecyclerVisitedObject.h"

#include <cassert>

namespace Memory {
class Recycler;
}

class FinalizableObject : public IRecyclerVisitedObject
{
public:
    virtual void OnMark() {}

    void Mark(RecyclerHeapHandle recycler) final
    {
        Mark(static_cast<Memory::Recycler*>(recycler));
    }

    void Trace(IRecyclerHeapMarkingContext* markingContext)
    {
        assert(false && "Trace called on object that isn't implemented by the host");
    }

    virtual void Mark(Memory::Recycler* recycler) = 0;
};
