//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace IR {
class Instr;
}

class IntOverflowDoesNotMatterRange {
private:
    IR::Instr *firstInstr;
    IR::Instr *const lastInstr;

    // These syms are required to have int values before the first instruction (before we start ignoring int overflows
    // in this on instructions in this range). Any bailouts necessary to force them to ints need to be inserted before
    // the range.
    BVSparse<JitArenaAllocator> symsRequiredToBeInt;
    BVSparse<JitArenaAllocator> symsRequiredToBeLossyInt; // these are a subset of the above bit-vector

    IntOverflowDoesNotMatterRange *const next;

public:
    IntOverflowDoesNotMatterRange(JitArenaAllocator *allocator, IR::Instr *firstInstr, IR::Instr *lastInstr,
                                  IntOverflowDoesNotMatterRange *next);

    IntOverflowDoesNotMatterRange(const IntOverflowDoesNotMatterRange &copy) = delete;
    IntOverflowDoesNotMatterRange &operator=(const IntOverflowDoesNotMatterRange &rhs) = delete;

    static IntOverflowDoesNotMatterRange *New(JitArenaAllocator *allocator, IR::Instr *firstInstr, IR::Instr *lastInstr,
                                              IntOverflowDoesNotMatterRange *next);

    void Delete(JitArenaAllocator *allocator);
    IR::Instr *FirstInstr() const;
    void SetFirstInstr(IR::Instr *firstInstr);
    IR::Instr *LastInstr() const;
    BVSparse<JitArenaAllocator> *SymsRequiredToBeInt();
    BVSparse<JitArenaAllocator> *SymsRequiredToBeLossyInt();
    IntOverflowDoesNotMatterRange *Next() const;
};
