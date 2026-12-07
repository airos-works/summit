#pragma once
#include <string>
#include <string_view>

namespace summit {

inline std::string MakeReaderProbeScript(std::string_view library)
{
    if (library.empty()) return {};
    std::string script("(() => {\n");
    script.append(library);
    return script + R"(
if (!['http:', 'https:'].includes(location.protocol)
    || !['text/html', 'application/xhtml+xml'].includes(document.contentType)
    || document.getElementsByTagName('*').length > 50000) return false;
return isProbablyReaderable(document);
})())";
}

inline std::string MakeReaderExtractScript(std::string_view readability, std::string_view purify, std::string_view extract)
{
    if (readability.empty() || purify.empty() || extract.empty()) return {};
    std::string script(readability);
    return script.append("\n;\n").append(purify).append("\n;\n").append(extract);
}

}
