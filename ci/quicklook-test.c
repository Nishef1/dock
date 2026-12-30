#include "search/quicklook_model.h"
#include <stdio.h>

static int failures;

#define CHECK(expression) do { if (!(expression)) { printf("quicklook:%d failed: %s\n", __LINE__, #expression); failures++; } } while (0)

int main(void)
{
    CHECK(look_line_count(L"") == 0);
    CHECK(look_line_count(L"one") == 1);
    CHECK(look_line_count(L"one\ntwo\n") == 2);
    CHECK(look_line_count(L"\n\nthree") == 3);

    wchar_t shown[12];
    const wchar_t *next = look_line(L"\tab\r\nsecond", shown, 12);
    CHECK(!wcscmp(shown, L"    ab"));
    next = look_line(next, shown, 12);
    CHECK(!wcscmp(shown, L"second") && !*next);
    next = look_line(L"a very long line\nb", shown, 12);
    CHECK(!wcscmp(shown, L"a very long") && !wcscmp(next, L"b"));

    CHECK(look_scroll(0.f, -3.f, 100, 20) == 0.f);
    CHECK(look_scroll(10.f, 3.f, 100, 20) == 13.f);
    CHECK(look_scroll(79.f, 3.f, 100, 20) == 80.f);
    CHECK(look_scroll(0.f, 3.f, 10, 20) == 0.f);

    CHECK(look_starts(true, false, LOOK_TYPING_MS));
    CHECK(!look_starts(true, false, LOOK_TYPING_MS - 1));
    CHECK(!look_starts(true, true, LOOK_TYPING_MS));
    CHECK(!look_starts(false, false, LOOK_TYPING_MS));
    return failures ? 1 : 0;
}
