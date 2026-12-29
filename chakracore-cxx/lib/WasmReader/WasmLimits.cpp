#include "WasmLimits.h"

#ifdef ENABLE_WASM
namespace Wasm {
uint32_t Limits::GetMaxTableSize() { return CONFIG_FLAG(WasmMaxTableSize); }

uint32_t Limits::GetMaxFunctionReturns() {
    if (CONFIG_FLAG(WasmMultiValue)) {
        return MaxFunctionReturns;
    }
    return 1;
}
} // namespace Wasm
#endif
