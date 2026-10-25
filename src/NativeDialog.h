#ifndef _CHROMA_NATIVE_DIALOG_H_
#define _CHROMA_NATIVE_DIALOG_H_

#include <string>

namespace Chroma {

// Shows the OS folder picker (Finder / Explorer / zenity-kdialog). Returns "" when cancelled or unavailable.
std::string PickFolderDialog(const std::string& initialDir, const std::string& title);

} // namespace Chroma

#endif
