//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once
#include <cstddef>

class AllocSizeMath {
    static constexpr size_t MaxMemory = static_cast<size_t>(-1);

public:
    // Works for both 32bit and 64bit size_t arithmetic. It's also pretty
    // optimal in the cases where either left or right or both are small, compile-
    // time constants.
    static size_t Add(size_t left, size_t right);

    // Optimized for right being a constant power of 2...
    static size_t Mul(size_t left, size_t right);

    static size_t Align(size_t size, size_t alignment);
};
