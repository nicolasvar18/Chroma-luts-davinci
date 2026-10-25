#ifndef _CHROMA_LOCALIZATION_H_
#define _CHROMA_LOCALIZATION_H_

#include <string>

namespace Chroma {

enum class Lang { English, Spanish };

// Language DaVinci Resolve is running in (read from its config.user.xml; falls back to the OS language).
Lang DetectUiLanguage();
void SetUiLanguage(Lang l);
Lang CurrentUiLanguage();

// Translate a UI string (English source). Unknown strings come back unchanged.
const char* T(const char* english);

} // namespace Chroma

#endif
