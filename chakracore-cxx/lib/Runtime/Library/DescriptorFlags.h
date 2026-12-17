#pragma once

namespace Js {
enum DescriptorFlags {
    None = 0x0, // No data/accessor descriptor
    Accessor = 0x1, // An accessor descriptor is present
    Data = 0x2, // A data descriptor is present
    Writable = 0x4, // Data descriptor is writable
    Const = 0x8, // Data is const, meaning we throw on attempt to write to it
    Proxy = 0x10, // data returned from proxy.
    None_NoProto = 0x20, // No data/accessor descriptor and stop traversing prototype chain
    WritableData = Data | Writable // Data descriptor is writable
};
}
