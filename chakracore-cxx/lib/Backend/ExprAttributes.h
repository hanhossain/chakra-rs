#pragma once

#include <cstdint>

class ExprAttributes {
protected:
    uint32_t attributes;

public:
    ExprAttributes(const uint32_t attributes = 0) : attributes(attributes) {}

    uint32_t Attributes() const { return attributes; }

private:
    static uint32_t BitMask(const uint32_t index) { return 1u << index; }

protected:
    void SetBitAttribute(const uint32_t index, const bool bit) {
        if (bit) {
            attributes |= BitMask(index);
        } else {
            attributes &= ~BitMask(index);
        }
    }
};
