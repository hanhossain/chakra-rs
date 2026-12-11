#include "IntOverflowDoesNotMatterRange.h"

#include "IR.h"
#include "Memory/Arena/JitArenaAllocator.h"
IntOverflowDoesNotMatterRange::IntOverflowDoesNotMatterRange(JitArenaAllocator *const allocator,
                                                             IR::Instr *const firstInstr, IR::Instr *const lastInstr,
                                                             IntOverflowDoesNotMatterRange *const next)
    : firstInstr(firstInstr), lastInstr(lastInstr), symsRequiredToBeInt(allocator), symsRequiredToBeLossyInt(allocator),
      next(next) {
    Assert(firstInstr);
    Assert(lastInstr);
    Assert(lastInstr->m_opcode == Js::OpCode::NoIntOverflowBoundary);
}
IntOverflowDoesNotMatterRange *IntOverflowDoesNotMatterRange::New(JitArenaAllocator *const allocator,
                                                                  IR::Instr *const firstInstr,
                                                                  IR::Instr *const lastInstr,
                                                                  IntOverflowDoesNotMatterRange *const next) {
    return JitAnew(allocator, IntOverflowDoesNotMatterRange, allocator, firstInstr, lastInstr, next);
}
void IntOverflowDoesNotMatterRange::Delete(JitArenaAllocator *const allocator) { JitAdelete(allocator, this); }
IR::Instr *IntOverflowDoesNotMatterRange::FirstInstr() const { return firstInstr; }
void IntOverflowDoesNotMatterRange::SetFirstInstr(IR::Instr *const firstInstr) {
    Assert(firstInstr);
    this->firstInstr = firstInstr;
}
IR::Instr *IntOverflowDoesNotMatterRange::LastInstr() const { return lastInstr; }
BVSparse<JitArenaAllocator> *IntOverflowDoesNotMatterRange::SymsRequiredToBeInt() { return &symsRequiredToBeInt; }
BVSparse<JitArenaAllocator> *IntOverflowDoesNotMatterRange::SymsRequiredToBeLossyInt() {
    return &symsRequiredToBeLossyInt;
}
IntOverflowDoesNotMatterRange *IntOverflowDoesNotMatterRange::Next() const { return next; }
