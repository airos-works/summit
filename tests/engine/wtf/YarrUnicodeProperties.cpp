// Yarr's tables of Unicode properties are generated with all of
// JavaScriptCore. The filter parser refuses such classes (\p{...}) in any
// case, so here none is known.
#include "config.h"
#include <JavaScriptCore/YarrParser.h>
#include <JavaScriptCore/YarrUnicodeProperties.h>

namespace JSC::Yarr {

std::optional<BuiltInCharacterClassID> unicodeMatchPropertyValue(WTF::String, WTF::String) { return std::nullopt; }
std::optional<BuiltInCharacterClassID> unicodeMatchProperty(WTF::String, CompileMode) { return std::nullopt; }
bool characterClassMayContainStrings(BuiltInCharacterClassID) { return false; }

} // namespace JSC::Yarr
