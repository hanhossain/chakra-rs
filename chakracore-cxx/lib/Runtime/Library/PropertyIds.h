#pragma once
#include "Interface/EnumHelp.h"

namespace Js {
BEGIN_ENUM_UINT(InternalPropertyIds)
#define INTERNALPROPERTY(n) n,
#include "Library/InternalPropertyList.h"
    Count,
END_ENUM_UINT()

BEGIN_ENUM_UINT(PropertyIds)
    _none = InternalPropertyIds::Count,
#define ENTRY_INTERNAL_SYMBOL(n) n,
#define ENTRY_SYMBOL(n, d) n,
#define ENTRY(n) n,
#define ENTRY2(n, s) n,
#include "Base/JnDirectFields.h"
    _countJSOnlyProperty,
END_ENUM_UINT()
}