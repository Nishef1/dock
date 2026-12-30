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
    EXPECT(L"90 min to hr", L"1.5 hr");
    EXPECT(L"2 weeks in days", L"14 days");
    EXPECT(L"1500 ms to s", L"1.5 s");
    EXPECT(L"90 min to km", NULL);

    EXPECT(L"150 + 15%", L"172.5");
    EXPECT(L"200 - 10%", L"180");
    EXPECT(L"100 + 10% + 10%", L"121");
    EXPECT(L"50% + 25%", L"0.75");
    EXPECT(L"100 + 2*10%", L"100.2");
    EXPECT(L"100 + (10%)", L"100.1");
    EXPECT(L"20% of 150", L"30");
    EXPECT(L"20% of 150 + 10", L"40");
    EXPECT(L"\x06F2\x06F0\x066A of \x06F1\x06F5\x06F0", L"30");
    EXPECT(L"20 of 150", NULL);

    EXPECT(L"sqrt(16)", L"4");
    EXPECT(L"sqrt(9)*2 + abs(-4)", L"10");
    EXPECT(L"2*sqrt(16)^2", L"32");
    EXPECT(L"round(2.5)", L"3");
    EXPECT(L"sin(pi/2) + cos(0)", L"2");
    EXPECT(L"sin(pi)", L"0");
    EXPECT(L"tan(0)+1", L"1");
    EXPECT(L"log(1000)", L"3");
    EXPECT(L"ln(e^2)", L"2");
    EXPECT(L"pi", L"3.141592654");
    EXPECT(L"10 % pi", L"0.5752220392");
    EXPECT(L"e", NULL);
    EXPECT(L"sqrt", NULL);
    EXPECT(L"sqrt 16", NULL);
    EXPECT(L"sqrt(-1)", NULL);
    EXPECT(L"pip", NULL);
    EXPECT(L"sing(1)", NULL);
    EXPECT(L"sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin("
           L"sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(sin(1", NULL);

    EXPECT(L"0xff to dec", L"255");
    EXPECT(L"255 to hex", L"0xFF");
    EXPECT(L"42 to bin", L"0b101010");
    EXPECT(L"0b101010 in oct", L"0o52");
    EXPECT(L"-255 to hex", L"-0xFF");
    EXPECT(L"0 to bin", L"0b0");
    EXPECT(L"0xff + 1", L"256");
    EXPECT(L"9007199254740992 to bin", L"0b100000000000000000000000000000000000000000000000000000");
    EXPECT(L"2.5 to hex", NULL);
    EXPECT(L"0xff to", NULL);
    EXPECT(L"0xffffffffffffffff to dec", NULL);
    EXPECT(L"0 b to kb", L"0 KB");
    EXPECT(L"5 km to kg", NULL);
    EXPECT(L"5 km to", NULL);

    return failures ? 1 : 0;
}
