//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// These definitions allow us to programmatically access a class' vtable for:
//
// 1. Cross-context marshalling: when an object needs to be marshalled, we
//    replace its vtable with another that will force the marshalling
//
// 2. Heap enumeration: for any instance that we want to report, basically
//    everything that inherits from RecyclableObject, we register the class'
//    vtable with the enumeration code. This allows us to compare a GC heap
//    address against the vtable list to determine whether it's a type we care about
//    (we don't distinguish between RecyclableObjects and other types
//    of storage in the GC heap).
//----------------------------------------------------------------------------

#pragma once

#include "Core/Assertions.h"

enum VirtualTableInfoCtorEnum
{
    VirtualTableInfoCtorValue
};

#define MAX_KNOWN_VTABLES 300

#define DEFINE_VALIDATE_HAS_VTABLE_CTOR(T)
#define DECLARE_VALIDATE_VTABLE_REGISTERED_NOBASE_ABSTRACT(T)
#define DECLARE_VALIDATE_VTABLE_REGISTERED_NOBASE(T)
#define DEFINE_VALIDATE_VTABLE_REGISTERED(T)
#define VALIDATE_HAS_VTABLE_CTOR(T, obj)

class VirtualTableInfoBase
{
public:
    static long GetVirtualTable(void * ptr) { return (*static_cast<long*>(ptr)); }
protected:
    static void SetVirtualTable(void * ptr, long vt) { *static_cast<long*>(ptr) = vt; }
};

template <typename T>
class VirtualTableInfo : public VirtualTableInfoBase
{
public:
    static long const Address;
    static long RegisterVirtualTable();
    static void SetVirtualTable(void * ptr);
    static bool HasVirtualTable(void * ptr) { return GetVirtualTable(ptr) == Address; }
};

template <typename T>
class VirtualTableRecorder
{
public:
    static void RecordVirtualTableAddress(long * vtableAddresses, int32_t value)
    {
        vtableAddresses[value] = VirtualTableInfo<T>::Address;

        // validate uniqueness of vtable
        bool isValueEqual = reinterpret_cast<T*>(&vtableAddresses[value])->DummyVirtualFunctionToHinderLinkerICF() == value;
        AssertOrFailFast(isValueEqual);
    }
};

#if !defined(USED_IN_STATIC_LIB)
#pragma warning(disable:4238) // class rvalue used as lvalue
template <typename T>
long const VirtualTableInfo<T>::Address = VirtualTableInfo<T>::RegisterVirtualTable();
#endif

#define DEFINE_VTABLE_CTOR_NOBASE_ABSTRACT(T) \
    T(VirtualTableInfoCtorEnum v) {} \
    enum RegisterVTableEnum { RegisterVTable = 1 };

#define DEFINE_VTABLE_CTOR_NOBASE(T) \
    friend class VirtualTableInfo<T>; \
    DEFINE_VTABLE_CTOR_NOBASE_ABSTRACT(T)

#define DEFINE_VTABLE_CTOR_ABSTRACT(T, Base) \
    T(VirtualTableInfoCtorEnum v) : Base(v) {}

#define DEFINE_VTABLE_CTOR_ABSTRACT_INIT(T, Base, ...) \
    T(VirtualTableInfoCtorEnum v) : Base(v), __VA_ARGS__ {}


#define DEFINE_VTABLE_CTOR(T, Base) \
    friend class VirtualTableInfo<T>; \
    DEFINE_VTABLE_CTOR_ABSTRACT(T, Base) \
    DEFINE_VALIDATE_VTABLE_REGISTERED(T);

#define DEFINE_VTABLE_CTOR_MEMBER_INIT(T, Base, Member) \
    friend class VirtualTableInfo<T>; \
    T(VirtualTableInfoCtorEnum v) : Base(v), Member(v) {} \
    DEFINE_VALIDATE_VTABLE_REGISTERED(T);


// Used by non-RecyclableObject
#define DEFINE_VTABLE_CTOR_NO_REGISTER(T, Base) \
    friend class VirtualTableInfo<T>; \
    DEFINE_VTABLE_CTOR_ABSTRACT(T, Base) \
    enum RegisterVTableEnum { RegisterVTable = 0 };

#define DEFINE_VTABLE_CTOR_INIT_NO_REGISTER(T, Base, ...) \
    friend class VirtualTableInfo<T>; \
    DEFINE_VTABLE_CTOR_ABSTRACT_INIT(T, Base, __VA_ARGS__) \
    enum RegisterVTableEnum { RegisterVTable = 0 };


#define DEFINE_GETCPPNAME_ABSTRACT() \
    virtual const char* GetCppName() const = 0;
#define DEFINE_GETCPPNAME() \
    virtual const char* GetCppName() const { return typeid(this).name(); }
