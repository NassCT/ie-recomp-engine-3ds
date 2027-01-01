#include "hle/picture_hold.h"

#include <cassert>

int main() {
    hle::PictureHold h;
    assert(h.shows(0, 0x100) && h.shows(1, 0x200)); // nothing was loaded

    // The picture under way when the state was taken is not shown, the next one is.
    h.start();
    assert(!h.shows(0, 0x100));
    h.transfers(0x1000, 0x110);
    assert(!h.shows(0, 0x110));
    h.clears(0x1000);
    h.transfers(0x1000, 0x100);
    assert(!h.shows(0, 0x110)); // it waits for the swap
    assert(h.shows(0, 0x100) && h.shows(0, 0x110));
    assert(!h.shows(1, 0x200)); // each screen for itself

    // Without a clear: the second picture from the same place.
    h.transfers(0x2000, 0x210);
    assert(!h.shows(1, 0x210));
    h.transfers(0x2000, 0x200);
    assert(h.shows(1, 0x200));

    // A screen that is not drawn again is shown all the same, after a moment.
    h.start();
    int waited = 0;
    while (!h.shows(0, 0x100)) waited++;
    assert(waited == hle::PictureHold::kLongest - 1);
}
