#pragma once
// Links to the page for the clipboard (#644): Copy Link with Highlight's
// text fragment and Copy as Markdown. docs/link-and-network-privacy.md.
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// url with a text directive (resources/text-fragment/selection-link.js makes
// it, "text=prefix-,start,end,-suffix"): "url#fragment:~:text=…", a
// directive the address had replaced, its own fragment kept. Nothing when
// the directive is not one (only "text=" and URL-safe characters).
std::optional<std::string> WithTextDirective(std::string_view url, std::string_view directive);
// "[title](url)": the title's whitespace collapsed and its brackets and
// backslashes escaped, the address's spaces, parentheses and angle brackets
// percent-encoded; the address stands in for an empty title.
std::string MarkdownLink(std::string_view title, std::string_view url);
}
