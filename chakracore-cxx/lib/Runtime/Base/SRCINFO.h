#pragma once

namespace Js {
// Created for every source buffer passed by host.
// This structure has all the details.
class SRCINFO {
    // We currently don't free SRCINFO object so we don't want to add extra variables here.
    // In future, when we do make it freeable and will be able to allocate more than one per Module,
    // we can move variables m_isGlobalFunc and m_isEval from FunctionBody.cpp here.
public:
    typename WriteBarrierFieldTypeTraits<SourceContextInfo *>::Type sourceContextInfo;
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type dlnHost; // Line number passed to ParseScriptText
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type
        ulColumnHost; // Column number on the line where the parse script text started
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type lnMinHost; // Line offset of first host-supplied line
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type ichMinHost; // Range of host supplied characters
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type ichLimHost;
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type
        ulCharOffset; // Char offset of the source text relative to the document. (Populated using IActiveScriptContext)
    typename WriteBarrierFieldTypeTraits<Js::ModuleID>::Type moduleID;
    typename WriteBarrierFieldTypeTraits<uint32_t>::Type grfsi;

    static SRCINFO *Copy(Recycler *recycler, const SRCINFO *srcInfo) {
        SRCINFO *copySrcInfo = RecyclerNew(recycler, SRCINFO, *srcInfo);
        return copySrcInfo;
    }

    SRCINFO() {}

    SRCINFO(const SRCINFO &other)
        : sourceContextInfo(other.sourceContextInfo), dlnHost(other.dlnHost), ulColumnHost(other.ulColumnHost),
          lnMinHost(other.lnMinHost), ichMinHost(other.ichMinHost), ichLimHost(other.ichLimHost),
          ulCharOffset(other.ulCharOffset), moduleID(other.moduleID), grfsi(other.grfsi) {}

    SRCINFO(SourceContextInfo *sourceContextInfo, uint32_t dlnHost, uint32_t ulColumnHost, uint32_t lnMinHost,
            uint32_t ichMinHost, uint32_t ichLimHost, uint32_t ulCharOffset, Js::ModuleID moduleID, uint32_t grfsi)
        : sourceContextInfo(sourceContextInfo), dlnHost(dlnHost), ulColumnHost(ulColumnHost), lnMinHost(lnMinHost),
          ichMinHost(ichMinHost), ichLimHost(ichLimHost), ulCharOffset(ulCharOffset), moduleID(moduleID), grfsi(grfsi) {
    }
};
} // namespace Js
