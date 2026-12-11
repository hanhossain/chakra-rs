#pragma once
#include "Core/Assertions.h"
#include "ExprAttributes.h"
#include "PlatformAgnostic/CommonTypedefs.h"
#include "ByteCode/OpLayouts.h"
#include "ValueRelativeOffset.h"

class ExprHash {
public:
    ExprHash() { this->opcode = 0; }
    ExprHash(int init) {
        Assert(init == 0);
        this->opcode = 0;
    }

    void Init(Js::OpCode opcode, ValueNumber src1Val, ValueNumber src2Val, ExprAttributes exprAttributes) {
        extern uint8_t OpCodeToHash[(int)Js::OpCode::Count];

        uint32_t opCodeHash = OpCodeToHash[(int)opcode];
        this->opcode = opCodeHash;
        this->src1Val = src1Val;
        this->src2Val = src2Val;
        this->attributes = exprAttributes.Attributes();

        // Assert too many opcodes...
        AssertMsg(this->opcode == (uint32_t)opCodeHash, "Opcode value too large for CSEs");
        AssertMsg(this->attributes == exprAttributes.Attributes(), "Not enough bits for expr attributes");

        // If value numbers are too large, just give up
        if (this->src1Val != src1Val || this->src2Val != src2Val) {
            this->opcode = 0;
            this->src1Val = 0;
            this->src2Val = 0;
            this->attributes = 0;
        }
    }

    Js::OpCode GetOpcode() { return (Js::OpCode)this->opcode; }
    ValueNumber GetSrc1ValueNumber() { return this->src1Val; }
    ValueNumber GetSrc2ValueNumber() { return this->src2Val; }
    ExprAttributes GetExprAttributes() { return this->attributes; }
    bool IsValid() { return this->opcode != 0; }

    operator uint() { return *(uint *)this; }

private:
    uint32_t opcode : 8;
    uint32_t src1Val : 11;
    uint32_t src2Val : 11;
    uint32_t attributes : 2;
};
