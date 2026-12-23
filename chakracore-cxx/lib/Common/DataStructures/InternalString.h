//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "DataStructures/CharacterBuffer.h"
#include "Memory/ArenaAllocator.h"

#include <string_view>

namespace Js
{
    class InternalString
    {
        typename WriteBarrierFieldTypeTraits<charcount_t>::Type m_charLength;
        typename WriteBarrierFieldTypeTraits<unsigned char>::Type m_offset;
        typename WriteBarrierFieldTypeTraits<const char16_t*>::Type m_content;

    public:
        InternalString() : m_charLength(0), m_content(nullptr), m_offset(0) { };
        InternalString(const char16_t* content, charcount_t charLength, unsigned char offset = 0);
        InternalString(const char16_t* content, _no_write_barrier_tag, charcount_t charLength, unsigned char offset = 0);

        static InternalString* New(ArenaAllocator* alloc, const char16_t* content, charcount_t length);
        static InternalString* New(Recycler* recycler, const char16_t* content, charcount_t length);
        static InternalString* NewNoCopy(ArenaAllocator* alloc, const char16_t* content, charcount_t length);

        inline charcount_t GetLength() const
        {
            return m_charLength;
        }

        inline const char16_t* GetBuffer() const
        {
            return m_content + m_offset;
        }

        inline std::u16string_view get_string_view() const {
            return {GetBuffer(), GetLength()};
        }
    };

    struct InternalStringComparer
    {
        inline static bool Equals(InternalString const& str1, InternalString const& str2)
        {
            return str1.GetLength() == str2.GetLength() &&
                str1.get_string_view() == str2.get_string_view();
        }

        inline static hash_t GetHashCode(InternalString const& str)
        {
            return JsUtil::CharacterBuffer<char16_t>::StaticGetHashCode(str.GetBuffer(), str.GetLength());
        }
    };
}

template<>
struct DefaultComparer<Js::InternalString> : public Js::InternalStringComparer {};
