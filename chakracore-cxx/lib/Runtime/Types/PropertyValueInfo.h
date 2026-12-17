#pragma once

namespace Js {
class PropertyRecordUsageCache;
class FunctionBody;
class PolymorphicInlineCache;
struct InlineCache;
class RecyclableObject;

// Cache property index and IsWritable info for UpdatePatch
class PropertyValueInfo {
    enum CacheInfoFlag {
        preventFalseReferenceFlag = 0x1, // avoid false positive for GC
        disablePrototypeCacheFlag = 0x2,
        enableStoreFieldCacheFlag = 0x4,
        defaultInfoFlags = preventFalseReferenceFlag | enableStoreFieldCacheFlag
    };

private:
    RecyclableObject *m_instance; // Slot owner instance
    PropertyIndex
        m_propertyIndex; // Slot index on m_instance for the property, or NoSlot to indicate the object can't cache
    PropertyAttributes m_attributes; // Attributes of the property -- only Writable is used
    InlineCacheFlags flags;
    CacheInfoFlag cacheInfoFlag;
    InlineCache *inlineCache;
    PolymorphicInlineCache *polymorphicInlineCache;
    FunctionBody *functionBody;

    RecyclableObject *prop; // Symbol or PropertyString associated with this property
    PropertyRecordUsageCache
        *propertyRecordUsageCache; // Usage cache for the Symbol or PropertyString `prop` (interior pointer).

    uint inlineCacheIndex;
    bool isFunctionPIC;
    bool allowResizingPolymorphicInlineCache;

    void Set(RecyclableObject *instance, PropertyIndex propertyIndex, PropertyAttributes attributes,
             InlineCacheFlags flags) {
        m_instance = instance;
        m_propertyIndex = propertyIndex;
        m_attributes = attributes;
        this->flags = flags;
    }

    void SetInfoFlag(CacheInfoFlag newFlag) { cacheInfoFlag = (CacheInfoFlag)(cacheInfoFlag | newFlag); }

    void ClearInfoFlag(CacheInfoFlag newFlag) { cacheInfoFlag = (CacheInfoFlag)(cacheInfoFlag & ~newFlag); }

    BOOL IsInfoFlagSet(CacheInfoFlag checkFlag) const { return (cacheInfoFlag & checkFlag) == checkFlag; }

public:
    PropertyValueInfo()
        : m_instance(NULL), m_propertyIndex(Constants::NoSlot), m_attributes(PropertyNone), flags(InlineCacheNoFlags),
          cacheInfoFlag(CacheInfoFlag::defaultInfoFlags), inlineCache(nullptr), polymorphicInlineCache(nullptr),
          prop(nullptr), propertyRecordUsageCache(nullptr), functionBody(nullptr),
          inlineCacheIndex(Constants::NoInlineCacheIndex), allowResizingPolymorphicInlineCache(true) {}

    RecyclableObject *GetInstance() const { return m_instance; }

    PropertyIndex GetPropertyIndex() const { return m_propertyIndex; }

    bool IsWritable() const { return (m_attributes & PropertyWritable) != 0; }

    bool IsEnumerable() const { return (m_attributes & PropertyEnumerable) != 0; }

    bool IsNoCache() const { return m_instance && m_propertyIndex == Constants::NoSlot; }

    void AddFlags(InlineCacheFlags newFlag) { flags = (InlineCacheFlags)(flags | newFlag); }

    InlineCacheFlags GetFlags() const { return flags; }

    PropertyAttributes GetAttributes() const { return m_attributes; }

    // Set property index and IsWritable cache info
    static void Set(PropertyValueInfo *info, RecyclableObject *instance, PropertyIndex propertyIndex,
                    PropertyAttributes attributes = PropertyWritable, InlineCacheFlags flags = InlineCacheNoFlags) {
        if (info) {
            info->Set(instance, propertyIndex, attributes, flags);
        }
    }

    static void SetCacheInfo(PropertyValueInfo *info, InlineCache *const inlineCache);
    static void SetCacheInfo(PropertyValueInfo *info, FunctionBody *const functionBody, InlineCache *const inlineCache,
                             const InlineCacheIndex inlineCacheIndex, const bool allowResizingPolymorphicInlineCache);
    static void SetCacheInfo(PropertyValueInfo *info, FunctionBody *const functionBody,
                             PolymorphicInlineCache *const polymorphicInlineCache,
                             const InlineCacheIndex inlineCacheIndex, const bool allowResizingPolymorphicInlineCache);

    template <typename TProperty>
    static void SetCacheInfo(_Out_ PropertyValueInfo *info, _In_opt_ TProperty *prop,
                             _In_ PolymorphicInlineCache *const polymorphicInlineCache, bool allowResizing) {
        SetCacheInfo(info, prop, prop->GetPropertyRecordUsageCache(), polymorphicInlineCache, allowResizing);
    }

    static void SetCacheInfo(_Out_ PropertyValueInfo *info, _In_opt_ RecyclableObject *prop,
                             _In_opt_ PropertyRecordUsageCache *const propertyRecordUsageCache,
                             _In_ PolymorphicInlineCache *const polymorphicInlineCache, bool allowResizing);
    static void SetCacheInfo(_Out_ PropertyValueInfo *info, _In_ PolymorphicInlineCache *const polymorphicInlineCache,
                             bool allowResizing);
    static void ClearCacheInfo(PropertyValueInfo *info);

    InlineCache *GetInlineCache() const { return this->inlineCache; }

    PolymorphicInlineCache *GetPolymorphicInlineCache() const { return this->polymorphicInlineCache; }

    FunctionBody *GetFunctionBody() const { return this->functionBody; }

    PropertyRecordUsageCache *GetPropertyRecordUsageCache() const { return this->propertyRecordUsageCache; }

    RecyclableObject *GetProperty() const { return this->prop; }

    uint GetInlineCacheIndex() const { return this->inlineCacheIndex; }

    bool AllowResizingPolymorphicInlineCache() const { return allowResizingPolymorphicInlineCache; }

    // Set to indicate the instance can't cache property index / IsWritable
    static void SetNoCache(PropertyValueInfo *info, RecyclableObject *instance) {
        Set(info, instance, Constants::NoSlot, PropertyNone, InlineCacheNoFlags);
    }

    static void DisablePrototypeCache(PropertyValueInfo *info, RecyclableObject *instance) {
        if (info) {
            info->SetInfoFlag(disablePrototypeCacheFlag);
        }
    }

    static bool PrototypeCacheDisabled(const PropertyValueInfo *info) {
        return (info != NULL) && !!info->IsInfoFlagSet(disablePrototypeCacheFlag);
    }

    static void DisableStoreFieldCache(PropertyValueInfo *info) {
        if (info) {
            info->ClearInfoFlag(enableStoreFieldCacheFlag);
        }
    }

    static bool IsStoreFieldCacheEnabled(const PropertyValueInfo *info) {
        return (info != NULL) && !!info->IsInfoFlagSet(enableStoreFieldCacheFlag);
    }

    bool IsStoreFieldCacheEnabled() const { return IsStoreFieldCacheEnabled(this); }
};
} // namespace Js
