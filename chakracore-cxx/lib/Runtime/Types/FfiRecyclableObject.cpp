#include "FfiRecyclableObject.h"

namespace Js {
bool VarIs_RecyclableObject(const JsValueRef &object) { return VarIs<RecyclableObject>(object); }

const RecyclableObject &VarTo_RecyclableObject(const JsValueRef &object) { return *VarTo<RecyclableObject>(object); }
} // namespace Js
