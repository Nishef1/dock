#include "system/media_model.h"
#undef NDEBUG
#include <assert.h>
int main(void)
{
    const int64_t s = MEDIA_SECOND;
    assert(media_elapsed(12*s, 10*s, 40*s, 2*s, 1.5, true) == 5*s);
    assert(media_elapsed(12*s, 10*s, 40*s, 2*s, 1.5, false) == 2*s);
    assert(media_elapsed(39*s, 10*s, 40*s, 7*s, 1.0, true) == 30*s);
    assert(media_elapsed(12*s, 10*s, 40*s, 0, 1.0, true) == 2*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 0.0) == 14*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 1.0) == 35*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 0.5) == 25*s);
    assert(media_seek(0, 0, 0, 0, 0.5) == -1);
    assert(media_seek(0, 40*s, 14*s, 14*s, 0.5) == -1);
    return 0;
}
