#pragma once

#include "TouchPan.h"
#include "Browser.h"
#include <functional>

namespace summit::win {

// Saved entries right under a field of a page (#968). The keyboard stays in
// the field: typing goes on there, and Window::handle gives the list the keys
// that choose. A page can neither read nor click it.
class FieldList {
public:
    struct Row {
        std::wstring label, detail;
    };
    struct Actions {
        std::function<void(size_t)> choose;
        std::function<void(size_t)> remove; // Shift+Delete; may be empty
        std::function<void()> closed; // without a choice
    };
    ~FieldList();
    // field: in the page, in CSS pixels of a page `width` of them wide.
    // `one` and `many` for a screen reader: "saved sign-in", "saved sign-ins".
    void open(Tab&, const double (&field)[4], double width, std::vector<Row>, const wchar_t* one, const wchar_t* many, Actions);
    // Other rows for the same field; none closes nothing, but hides it.
    void update(std::vector<Row>);
    bool isOpen() const { return tab; }
    int64_t tabID() const { return tab; }
    void close();
    // Whether the list takes this message.
    bool handle(const MSG&);

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    Window* window() const;
    void place();
    void paint(HDC, RECT) const;
    int rowHeight() const;
    int rowAt(int y) const;
    void select(int);
    void choose(int);
    bool stillThere() const;

    HWND hwnd = nullptr;
    int64_t tab = 0;
    RECT field {}, page {}, frame {}; // on the screen; the page and window when it opened
    std::vector<Row> rows;
    std::wstring one, many;
    Actions actions;
    TouchPan pan;
    int selected = -1, hover = -1, first = 0, wheel = 0;
    ULONGLONG opened = 0;
};
}
