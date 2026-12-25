// Lua as a script language (design v3 4.9). No Lua type is visible from the outside.
#pragma once

#include "script/language.h"

#include <string>

namespace vx::script {

LanguageInfo luaLanguage();

// For the Lua language server: everything that scripts can use, for code completion in the user's editor.
std::string luaDefinitions();

} // namespace vx::script
