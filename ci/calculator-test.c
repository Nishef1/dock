#include "search/calculator.h"
#include <stdio.h>

static int failures;

static void expect(const wchar_t *query, const wchar_t *shown, int line)
{
    CalcAnswer answer;
    bool ok = calculator_answer(query, &answer);
    if (shown ? ok && !wcscmp(answer.shown, shown) : !ok) return;
    printf("calculator:%d failed: got %ls\n", line, ok ? answer.shown : L"nothing");
    failures++;
}

#define EXPECT(query, shown) expect(query, shown, __LINE__)

int main(void)
{
    EXPECT(L"2+3*4", L"14");
    EXPECT(L"(2+3)*4", L"20");
    EXPECT(L"2^3^2", L"512");
    EXPECT(L"-2^2", L"-4");
    EXPECT(L"10 % 3", L"1");
    EXPECT(L"50%", L"0.5");
    EXPECT(L"200*15%", L"30");
    EXPECT(L"7/2=", L"3.5");
    EXPECT(L"0.1+0.2", L"0.3");
    EXPECT(L"1,000 * 3", L"3000");
    EXPECT(L"6\x00D7" L"7", L"42");
    EXPECT(L"\x06F1\x06F2+\x06F3", L"15");
    EXPECT(L"2*(3+4", L"14");

    EXPECT(L"", NULL);
    EXPECT(L"42", NULL);
    EXPECT(L"-5", NULL);
    EXPECT(L"1/0", NULL);
    EXPECT(L"2+", NULL);
    EXPECT(L"2 3", NULL);
    EXPECT(L"7zip", NULL);
    EXPECT(L"1.2.3+1", NULL);
    EXPECT(L"((((((((((((((((((((((((((((((((((((((((((((((((1+1", NULL);

    EXPECT(L"10 km to mi", L"6.213711922 mi");
    EXPECT(L"1in in cm", L"2.54 cm");
    EXPECT(L"2 lb to g", L"907.18474 g");
    EXPECT(L"100 C to F", L"212 \x00B0" L"F");
    EXPECT(L"-40 f in c", L"-40 \x00B0" L"C");
    EXPECT(L"0 c to k", L"273.15 K");
    EXPECT(L"1 GiB to MiB", L"1024 MiB");
    EXPECT(L"1 gb to mb", L"1000 MB");
    EXPECT(L"5 km to kg", NULL);
    EXPECT(L"5 km to", NULL);

    return failures ? 1 : 0;
}
