#pragma once
#include "PlatformAgnostic/CommonTypedefs.h"
namespace Memory {
class Verifier {
public:
    static bool IsAll(byte* buffer, size_t size, byte c);
};
}
