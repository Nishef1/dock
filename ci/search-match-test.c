#include "search/match_model.h"
#include "search/index.h"
#include <stdio.h>

static int failures;

#define CHECK(expr) do { if (!(expr)) { printf("search-match:%d failed: %s\n", __LINE__, #expr); failures++; } } while (0)

int main(void)
{
    CHECK(search_match_tokens_w(L"Visual Studio Code", L"vs code") == 3);
    CHECK(search_match_tokens_w(L"Visual Studio Code", L"code studio") == 3);
    CHECK(search_match_tokens_w(L"Visual Studio Code", L"vsc") == 3);
    CHECK(search_match_tokens_w(L"Visual Studio Code", L"VS") == 3);
    CHECK(search_match_tokens_w(L"Google Chrome", L"chrome") == 3);
    CHECK(search_match_tokens_w(L"Google Chrome", L"GOOGLE") == 4);
    CHECK(search_match_tokens_w(L"Google Chrome", L"google chrome") == 5);
    CHECK(search_match_tokens_w(L"YouTube - Google Chrome", L"chrome youtube") == 3);
    CHECK(search_match_tokens_w(L"Clipboard History", L"clip hist") == 3);
    CHECK(search_match_tokens_w(L"Calculator", L"chr") == 0);
    CHECK(search_match_tokens_w(L"\u06A9\u062A\u0627\u0628 \u0645\u0646", L"\u0643\u062A\u0627\u0628") == 4);
    CHECK(search_match_tokens_w(L"\u06CC\u0627\u062F\u062F\u0627\u0634\u062A", L"\u064A\u0627\u062F") == 4);
    CHECK(search_match_tokens_w(L"\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645", L"\u0645\u06CC\u062E\u0648\u0627\u0647\u0645") == 5);
    CHECK(search_stem_len_utf8("README.md", 9, false) == 6);
    CHECK(search_stem_len_utf8("my.folder", 9, true) == 9);
    CHECK(search_stem_len_utf8(".gitignore", 10, false) == 10);
    bool bnd = false;
    CHECK(search_ascii_find("my_dock_icon.svg", 16, "ICON", 4, &bnd) == 8 && bnd);
    CHECK(search_ascii_find("Microsoft", 9, "soft", 4, &bnd) == 5 && !bnd);
    CHECK(search_folder_weight_utf8("AppData", 7) < 0.0);
    CHECK(search_folder_weight_utf8("node_modules", 12) < 0.0);
    CHECK(search_folder_weight_utf8("Documents", 9) > 0.0);
    CHECK(search_folder_weight_utf8("build", 5) < 0.0 && search_folder_weight_utf8("build", 5) > search_folder_weight_utf8("AppData", 7));
    wchar_t parent[64];
    search_parent_label(L"C:\\Users\\PC\\Downloads\\report.pdf", parent);
    CHECK(!wcscmp(parent, L"Downloads"));
    search_parent_label(L"D:\\file.txt", parent);
    CHECK(!wcscmp(parent, L"D:"));
    return failures ? 1 : 0;
}
