#include "ThreadConfiguration.h"

ThreadConfiguration::ThreadConfiguration(bool enableExperimentalFeatures) {
    CopyGlobalFlags();
    if (enableExperimentalFeatures) {
        EnableExperimentalFeatures();
        ResetExperimentalFeaturesFromConfig();
    }
}

#define DEFINE_FLAG(threadFlag, globalFlag) \
    bool ThreadConfiguration::threadFlag() const { return m_##globalFlag; }
#define FLAG(threadFlag, globalFlag) DEFINE_FLAG(threadFlag, globalFlag)
#define FLAG_RELEASE(threadFlag, globalFlag) DEFINE_FLAG(threadFlag, globalFlag)
#include "ThreadConfigFlagsList.h"
#undef FLAG_RELEASE
#undef FLAG
#undef DEFINE_FLAG

void ThreadConfiguration::CopyGlobalFlags() {
    std::unique_lock autocs(Js::Configuration::Global.flags.csExperimentalFlags);

#define FLAG(threadFlag, globalFlag) m_##globalFlag = CONFIG_FLAG(globalFlag);
#define FLAG_RELEASE(threadFlag, globalFlag) m_##globalFlag = CONFIG_FLAG_RELEASE(globalFlag);
#include "ThreadConfigFlagsList.h"
#undef FLAG_RELEASE
#undef FLAG
}

void ThreadConfiguration::ResetExperimentalFeaturesFromConfig() {
    // If a flag was overridden using config/command line it should take precedence
    if (Js::Configuration::Global.flags.IsEnabled(Js::Flag::ESDynamicImportFlag)) {
        m_ESDynamicImport = (Js::Configuration::Global.flags.ESDynamicImport);
    }
    if (Js::Configuration::Global.flags.IsEnabled(Js::Flag::ES6RegExPrototypePropertiesFlag)) {
        m_ES6RegExPrototypeProperties = (Js::Configuration::Global.flags.ES6RegExPrototypeProperties);
    }
    if (Js::Configuration::Global.flags.IsEnabled(Js::Flag::ES6RegExSymbolsFlag)) {
        m_ES6RegExSymbols = (Js::Configuration::Global.flags.ES6RegExSymbols);
    }
    if (Js::Configuration::Global.flags.IsEnabled(Js::Flag::ESSharedArrayBufferFlag)) {
        m_ESSharedArrayBuffer = (Js::Configuration::Global.flags.ESSharedArrayBuffer);
    }
}
