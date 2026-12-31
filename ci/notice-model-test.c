#include "ui/notice_model.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
int main(void)
{
    const NoticeRect screen = {-1920, 31, 0, 1040};
    NoticePoint top_left = notice_origin(screen, 340, 77, 12, NOTICE_TOP_LEFT);
    NoticePoint bottom_right = notice_origin(screen, 340, 77, 12, NOTICE_BOTTOM_RIGHT);
    NoticePoint center = notice_origin(screen, 340, 77, 12, NOTICE_TOP_CENTER);
    assert(top_left.x == -1908 && top_left.y == 43);
    assert(bottom_right.x == -352 && bottom_right.y == 951);
    assert(center.x == -1130 && center.y == 43);
    assert(notice_stack_y(top_left.y, NOTICE_TOP_LEFT, 85) == 128);
    assert(notice_stack_y(bottom_right.y, NOTICE_BOTTOM_RIGHT, 85) == 866);
    NoticePoint left = notice_offset(NOTICE_BOTTOM_RIGHT, NOTICE_FROM_LEFT);
    NoticePoint below = notice_offset(NOTICE_BOTTOM_RIGHT, NOTICE_FROM_BOTTOM);
    NoticePoint auto_top = notice_offset(NOTICE_TOP_CENTER, NOTICE_FROM_EDGE);
    NoticePoint auto_right = notice_offset(NOTICE_TOP_RIGHT, NOTICE_FROM_EDGE);
    assert(left.x == -1 && left.y == 0);
    assert(below.x == 0 && below.y == 1);
    assert(auto_top.x == 0 && auto_top.y == -1);
    assert(auto_right.x == 1 && auto_right.y == 0);
    const NoticePose start = notice_pose(0.f, false, false);
    const NoticePose half = notice_pose(0.5f, false, false);
    const NoticePose final = notice_pose(1.f, false, false);
    assert(start.opacity == 0.f && start.shift == 1.f);
    assert(half.opacity > .5f && half.shift < .5f);
    assert(final.opacity == 1.f && final.shift == 0.f);
    const NoticePose close = notice_pose(1.f, true, false);
    assert(close.opacity == 0.f && close.shift == 1.f);
    assert(notice_pose(-5.f, false, false).opacity == 0.f);
    assert(notice_pose(8.f, true, false).opacity == 0.f);
    assert(notice_pose(0.3f, false, true).shift < 0.f && notice_pose(1.f, false, true).shift == 0.f);
    assert(notice_pose(0.3f, true, true).shift >= 0.f);
    assert(notice_new_volumes(0x10u, 0x30u, false) == 0x20u);
    assert(notice_new_volumes(0, 0x30u, true) == 0);
    assert(notice_new_volumes(0, UINT32_MAX, false) == UINT32_C(0x03ffffff));
    const uint32_t prior[] = {8, 7, 6};
    const uint32_t reordered[] = {6, 8};
    const uint32_t newer[] = {8, 10, 7};
    assert(!notice_new_ids(prior, 3, reordered, 2));
    assert(notice_new_ids(prior, 3, newer, 3));
    assert(!notice_new_ids(prior, 3, newer, 0));
    assert(notice_new_ids(prior, 0, newer, 3));
    assert(notice_badge_radius(1.f) == 0.f);
    assert(notice_badge_radius(0.f) == 1.f);
    assert(notice_badge_radius(.6f) > 1.f);
    assert(notice_badge_remaining(1.f) == 1.f);
    assert(notice_badge_remaining(.5f) == 0.f);
    assert(notice_bell_angle(0.f) == 0.f && notice_bell_angle(1.f) == 0.f);
    assert(notice_bell_angle(.94f) > .3f && notice_bell_angle(.81f) < -.2f);
    assert(fabsf(notice_bell_angle(.06f)) < .01f);
    const uint32_t previous[] = {4, 3};
    assert(!notice_new_id(previous, 2, 3));
    assert(notice_new_id(previous, 2, 2));
    assert(!notice_should_banner(false, true, false, false));
    assert(!notice_should_banner(true, false, false, false));
    assert(!notice_should_banner(true, true, true, false));
    assert(!notice_should_banner(true, true, false, true));
    assert(notice_should_banner(true, true, false, false));
    assert(!notice_xml_has_actions(NULL));
    assert(!notice_xml_has_actions("<toast><visual/></toast>"));
    assert(!notice_xml_has_actions("<toast><actions><action content=\"Settings\" placement=\"contextMenu\"/></actions></toast>"));
    assert(notice_xml_has_actions("<actions><action content=\"Reply\"/><action placement=\"contextMenu\"/></actions>"));
    assert(!notice_xml_has_actions("<toast scenario=\"reminder\"><actions><action activationType=\"background\" content=\"Close\" arguments=\"3|1|Default|Chrome|0|https://example/|id\"/><action content=\"Go to Chrome notification settings\" placement=\"contextMenu\" activationType=\"foreground\" arguments=\"2|1|Default|Chrome|0|https://example/|id\"/></actions></toast>"));
    assert(!notice_xml_has_actions("<toast scenario=\"reminder\"><actions><action activationType=\"system\" content=\"Dismiss\" arguments=\"dismiss\"/></actions></toast>"));
    assert(notice_xml_has_actions("<toast scenario=\"reminder\"><actions><action activationType=\"foreground\" content=\"Snooze\" arguments=\"snooze\"/></actions></toast>"));
    assert(notice_xml_has_actions("<toast scenario=\"reminder\"><actions><action activationType=\"background\" content=\"Reply\" arguments=\"1|1|Default|Chrome|0|https://example/|id\"/></actions></toast>"));
    assert(notice_xml_has_actions("<toast scenario=\"alarm\"/>"));
    assert(notice_xml_has_actions("<toast scenario=\"incomingCall\"/>"));
    assert(notice_xml_has_actions("<actions><input id=\"reply\" type=\"text\"/></actions>"));
    const uint64_t minute = UINT64_C(600000000), now = minute * 60 * 24 * 40;
    assert(notice_age(now, 0).unit == 0);
    assert(notice_age(now, now - minute / 2).unit == 'n' && notice_age(now, now + minute).unit == 'n');
    assert(notice_age(now, now - minute * 59).value == 59 && notice_age(now, now - minute * 59).unit == 'm');
    assert(notice_age(now, now - minute * 60).value == 1 && notice_age(now, now - minute * 60).unit == 'h');
    assert(notice_age(now, now - minute * 60 * 49).value == 2 && notice_age(now, now - minute * 60 * 49).unit == 'd');
    wchar_t otp[12];
    assert(notice_find_otp(L"Verification Code", L"Your code is 482910.", otp) && !wcscmp(otp, L"482910"));
    assert(notice_find_otp(L"\x06A9\x062F \x062A\x0627\x06CC\x06CC\x062F", L"\x06A9\x062F \x0648\x0631\x0648\x062F: \x06F5\x06F2\x06F9\x06F1\x06F8\x06F3", otp) && !wcscmp(otp, L"529183"));
    assert(!notice_find_otp(L"Invoice", L"Total paid: $1234", otp));
    assert(!notice_find_otp(L"Order update", L"Package arrived at 14:30", otp));
    return 0;
}
