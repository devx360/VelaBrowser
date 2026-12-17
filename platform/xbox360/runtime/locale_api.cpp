#include <xtl.h>
#include <xconfig.h>
#include "locale_api.h"

extern "C" const char* xc_runtime_default_locale(void)
{
    // Language from the title API. Region-specific preferences can be added
    // through XGetLocale; do not claim a region the user has not selected.
    switch (XGetLanguage()) {
    case XC_LANGUAGE_JAPANESE: return "ja";
    case XC_LANGUAGE_GERMAN: return "de";
    case XC_LANGUAGE_FRENCH: return "fr";
    case XC_LANGUAGE_SPANISH: return "es";
    case XC_LANGUAGE_ITALIAN: return "it";
    case XC_LANGUAGE_KOREAN: return "ko";
    case XC_LANGUAGE_TCHINESE: return "zh_Hant";
    case XC_LANGUAGE_PORTUGUESE: return "pt";
    case XC_LANGUAGE_POLISH: return "pl";
    case XC_LANGUAGE_RUSSIAN: return "ru";
    case XC_LANGUAGE_SWEDISH: return "sv";
    case XC_LANGUAGE_TURKISH: return "tr";
    case XC_LANGUAGE_BNORWEGIAN: return "nb";
    case XC_LANGUAGE_DUTCH: return "nl";
    case XC_LANGUAGE_SCHINESE: return "zh_Hans";
    case XC_LANGUAGE_ENGLISH: return "en";
    default: return "en"; // Documented shell fallback for unknown language IDs.
    }
}
