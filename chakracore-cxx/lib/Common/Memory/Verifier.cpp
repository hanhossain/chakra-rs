#include "Verifier.h"
bool Verifier::IsAll(byte *buffer, size_t size, byte c) {
    return size == 0 || ((*buffer == c) && (size == 1 || memcmp(buffer, buffer + 1, size - 1) == 0));
}
