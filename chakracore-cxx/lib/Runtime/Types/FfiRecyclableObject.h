#pragma once
using JsValueRef = void *;

namespace Js {
bool VarIs_RecyclableObject(const JsValueRef &object);
const RecyclableObject &VarTo_RecyclableObject(const JsValueRef &object);
} // namespace Js
