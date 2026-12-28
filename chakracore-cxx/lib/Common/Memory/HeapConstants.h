//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Core/SysInfo.h"

class HeapConstants {
public:
    static constexpr uint MaxSmallObjectSize = 768;
    static constexpr uint MaxMediumObjectSize = 8 * 1024; // Maximum medium object size is 8K
    static constexpr uint ObjectAllocationShift = 4; // 16
    static constexpr uint ObjectGranularity = 1 << ObjectAllocationShift;
    static constexpr uint BucketCount = (MaxSmallObjectSize >> ObjectAllocationShift);
    static constexpr uint MediumObjectGranularity = 256;
    static constexpr uint MediumBucketCount = (MaxMediumObjectSize - MaxSmallObjectSize) / MediumObjectGranularity;
};

///
/// BlockAttributes are used to determine the allocation characteristics of a heap block
/// These include the number of pages to allocate, the object capacity of the block
/// and the shape of the object's bit vectors
///
class SmallAllocationBlockAttributes {
public:
    static constexpr size_t MinObjectSize = HeapConstants::ObjectGranularity;

    static constexpr size_t PageCount = 1;
    static constexpr size_t BitVectorCount =
        ((PageCount * AutoSystemInfo::PageSize) / HeapConstants::ObjectGranularity);
    static constexpr ushort MaxAddressBit = BitVectorCount - 1;
    static constexpr uint BucketCount = HeapConstants::BucketCount;
    static constexpr size_t BucketGranularity = HeapConstants::ObjectGranularity;
    static constexpr uint MaxObjectSize = HeapConstants::MaxSmallObjectSize;
    static constexpr uint MaxObjectCount = PageCount * AutoSystemInfo::PageSize / HeapConstants::ObjectGranularity;
    static constexpr uint MaxSmallObjectCount = MaxObjectCount;
    static constexpr uint ObjectCountPerPage = AutoSystemInfo::PageSize / HeapConstants::ObjectGranularity;

    // This is there for RecyclerSweep to distinguish which bucket index to use
    static constexpr bool IsSmallBlock = true;
    static constexpr bool IsMediumBlock = false;
    static constexpr bool IsLargeBlock = false;

    static BOOL IsAlignedObjectSize(size_t sizeCat);
};

class MediumAllocationBlockAttributes {
public:
    static constexpr size_t PageCount = 8;
    static constexpr size_t MinObjectSize = HeapConstants::MaxSmallObjectSize;
    static constexpr ushort BitVectorCount =
        ((PageCount * AutoSystemInfo::PageSize) / HeapConstants::ObjectGranularity);
    static constexpr size_t MaxAddressBit = (BitVectorCount - 1);
    static constexpr uint MaxObjectSize = HeapConstants::MaxMediumObjectSize;
    static constexpr uint BucketCount = HeapConstants::MediumBucketCount;
    static constexpr size_t BucketGranularity = HeapConstants::MediumObjectGranularity;
    static constexpr uint MaxObjectCount = PageCount * AutoSystemInfo::PageSize / (MinObjectSize + BucketGranularity);
    static constexpr uint MaxSmallObjectCount = PageCount * AutoSystemInfo::PageSize / HeapConstants::ObjectGranularity;
    static constexpr uint ObjectCountPerPage = AutoSystemInfo::PageSize / MinObjectSize;

    // This is there for RecyclerSweep to distinguish which bucket index to use
    static constexpr bool IsSmallBlock = false;
    static constexpr bool IsMediumBlock = true;
    static constexpr bool IsLargeBlock = false;

    static BOOL IsAlignedObjectSize(size_t sizeCat);
};

class LargeAllocationBlockAttributes {
public:
    // This is there for RecyclerSweep to distinguish which bucket index to use
    static constexpr bool IsSmallBlock = false;
    static constexpr bool IsMediumBlock = false;
    static constexpr bool IsLargeBlock = true;
};
