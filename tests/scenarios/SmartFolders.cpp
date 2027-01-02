#include "Scenario.h"
#include "core/BookmarkQueries.h"

namespace {
using namespace summit;

BookmarkNode Query(std::string url)
{
    BookmarkNode node;
    node.title = "Saved search";
    node.url = url;
    return node;
}

const BookmarkNode toolbar = Query("place:folder=TOOLBAR");
const PageRecord article{"https://news.example/article", "Local news", 1700000000};

SCENARIO(smart_folder_live_menu)
{
    Bookmarks marks;
    REQUIRE(marks.Add({toolbar.url, "Shortcuts"}, kOtherBookmarksFolder));
    auto saved = marks.Other();
    REQUIRE(marks.Add(article, kBookmarksBarFolder));
    auto menu = BookmarkMenuFolder(marks.Other(), marks, {});
    REQUIRE(menu.children.size() == 1);
    const auto& expanded = menu.children.front();
    REQUIRE(expanded.folder && expanded.title == "Shortcuts");
    REQUIRE(expanded.children == marks.Bar().children);
    REQUIRE(marks.Other() == saved);
    REQUIRE(marks.RemoveURL(article.url));
    REQUIRE(SmartFolderPages(saved.children.front(), marks, {}).empty());
}

SCENARIO(smart_folder_empty_placeholder)
{
    auto menu = BookmarkMenuFolder(toolbar, {}, {});
    REQUIRE(menu.folder && menu.children.size() == 1);
    REQUIRE(menu.children[0].title == "No results" && menu.children[0].url.empty());
}

SCENARIO(smart_folder_invalid_search)
{
    auto menu = BookmarkMenuFolder(Query("place:folder=-1"), {}, {article});
    REQUIRE(menu.children.size() == 1);
    const auto& note = menu.children.front();
    REQUIRE(!note.title.empty() && note.title != "No results");
    REQUIRE(note.url.empty() && !note.folder);
}

SCENARIO(smart_folder_circular_menu)
{
    Bookmarks marks;
    REQUIRE(marks.Add({"place:folder=UNFILED_BOOKMARKS", "Other"}, kBookmarksBarFolder));
    REQUIRE(marks.Add({toolbar.url, "Bar"}, kOtherBookmarksFolder));
    auto menu = BookmarkMenuFolder(toolbar, marks, {});
    REQUIRE(menu.children.size() == 1 && menu.children[0].children.size() == 1);
    const auto& loop = menu.children[0].children[0];
    REQUIRE(loop.folder && loop.children.size() == 1);
    REQUIRE(loop.children[0].title.find("circular") != std::string::npos && loop.children[0].url.empty());
}

SCENARIO(smart_folder_sibling_queries)
{
    Bookmarks marks;
    REQUIRE(marks.Add({toolbar.url, "First"}, kOtherBookmarksFolder));
    REQUIRE(marks.Add({toolbar.url, "Second"}, kOtherBookmarksFolder));
    REQUIRE(marks.Add(article, kBookmarksBarFolder));
    auto menu = BookmarkMenuFolder(marks.Other(), marks, {});
    REQUIRE(menu.children.size() == 2);
    for (const auto& sibling : menu.children)
        REQUIRE(sibling.children == marks.Bar().children);
}

SCENARIO(smart_folder_unexpanded_search)
{
    Bookmarks marks;
    REQUIRE(marks.Add({"place:terms=news", "News"}, kBookmarksBarFolder));
    REQUIRE(marks.Add({"place:folder=UNFILED_BOOKMARKS", "Other"}, kBookmarksBarFolder));
    REQUIRE(marks.Add(article, kOtherBookmarksFolder));
    auto menu = BookmarkMenuFolder(Query(toolbar.url + "&expandQueries=0"), marks, {article});
    REQUIRE(menu.children.size() == 2);
    REQUIRE(menu.children[0] == marks.Bar().children[0]);
    REQUIRE(menu.children[1].folder && menu.children[1].children == marks.Other().children);
}

SCENARIO(smart_folder_history_search)
{
    auto search = Query("place:terms=news");
    auto menu = BookmarkMenuFolder(search, {}, {article, {"https://shop.example/", "Home", article.visited}});
    REQUIRE(menu.children.size() == 1);
    REQUIRE(menu.children[0].title == article.title && menu.children[0].url == article.url);
}

SCENARIO(smart_folder_individual_visits)
{
    PageRecord page = article;
    page.visits = 2;
    page.visitTimes = {1700000000000000, 1699900000000000};
    auto menu = BookmarkMenuFolder(Query("place:type=1&sort=4"), {}, {page});
    REQUIRE(menu.children.size() == page.visitTimes.size());
    for (size_t i = 0; i < page.visitTimes.size(); ++i) {
        REQUIRE(menu.children[i].url == article.url);
        REQUIRE(menu.children[i].title == article.title + " — " + FormatBookmarkVisitTime(page.visitTimes[i]));
    }
}

SCENARIO(smart_folder_open_direct_pages)
{
    Bookmarks marks;
    REQUIRE(marks.Add(article, kBookmarksBarFolder));
    auto subfolder = marks.AddFolder(kBookmarksBarFolder, "More");
    REQUIRE(subfolder && marks.Add({"https://nested.example/", "Nested"}, subfolder));
    REQUIRE(marks.AddSeparator(kBookmarksBarFolder));
    REQUIRE(marks.Add({"javascript:void(0)", "Script"}, kBookmarksBarFolder));
    REQUIRE(marks.Add({"place:terms=news", "Search"}, kBookmarksBarFolder));
    REQUIRE(marks.Add({"https://last.example/", "Last"}, kBookmarksBarFolder));
    REQUIRE(SmartFolderPages(toolbar, marks, {article}) == std::vector<std::string>{article.url, "https://last.example/"});
}

SCENARIO(smart_folder_open_limit)
{
    Bookmarks marks;
    std::vector<std::string> pages;
    for (int i = 0; i < 52; ++i) {
        pages.push_back("https://example.org/" + std::to_string(i));
        REQUIRE(marks.Add({pages.back(), "Page"}, kBookmarksBarFolder));
    }
    pages.resize(50);
    REQUIRE(SmartFolderPages(toolbar, marks, {}) == pages);
}

SCENARIO(smart_folder_open_sorted_selection)
{
    auto search = Query("place:sort=4&maxResults=2");
    PageRecord latest{"https://latest.example/", "Latest", article.visited + 1};
    PageRecord early{"https://early.example/", "Earlier", article.visited - 1};
    REQUIRE(SmartFolderPages(search, {}, {early, article, latest}) == std::vector<std::string>{latest.url, article.url});
}
}
