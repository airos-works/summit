#pragma once

#include "CloudSync.h"
#include <map>

namespace summit::sync {
// Native settings render these rows using their own controls. A failed
// sign-in can retain labels and choices. Passwords never enter a web page, URL,
// preference, status snapshot or UI description.
enum class RowKind { Heading, Note, Problem, Provider, Interval, Text, Password, Choice, Primary, Button };
struct MenuOption {
    std::string id, label;
    bool operator==(const MenuOption&) const = default;
};
struct Row {
    RowKind kind;
    std::string id, label, value;
    std::vector<MenuOption> options{};
    bool operator==(const Row&) const = default;
};
using ReadField = std::function<std::string(const std::string& id)>;

class Panel {
public:
    explicit Panel(Service* service) : fService(service) {}
    // Redraw only when the page changes. A timer must not disturb typing.
    bool Refresh();
    const std::vector<Row>& Rows() const { return fRows; }
    std::string MenuValue(const std::string& id, size_t index) const;
    bool ChangesCategories(const ReadField&) const;
    bool NeedsVerification(const std::string& action, const ReadField&) const;
    void Press(const std::string& action, const ReadField&);

private:
    Service* const fService;
    enum class Page { Home, Join, Create, Reauthorize, Disconnect };
    Page fPage = Page::Home;
    std::string fProvider = kProviders[0].id;
    Status fLast;
    std::vector<Row> fRows;
    std::map<std::string, std::string> fDraft;
    bool fSubmitted = false;

    std::vector<Row> Build(const Status&) const;
    void Storage(std::vector<Row>&, const std::string& provider) const;
    void Choices(std::vector<Row>&, const Status&) const;
};
}
