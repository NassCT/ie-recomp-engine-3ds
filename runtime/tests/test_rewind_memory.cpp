// How much the rewind may keep, from the memory the PC has left.
#include "rewind_memory.h"

#include <cstdio>

namespace {

int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("line %d: %s\n", __LINE__, #x), failures++; \
    } while (0)

void memory() {
    using namespace rewind_memory;
    const auto mb = [](uint64_t n) { return n * kMegabyte; };
    CHECK(budget(kFull, mb(200), 0) == kFull);         // the system does not say
    CHECK(budget(kFull, mb(200), mb(3000)) == kFull);
    CHECK(budget(kFull, mb(200), mb(450)) == kFull);   // little, and enough
    CHECK(budget(kFull, mb(200), mb(350)) == mb(150)); // what is missing is given back
    CHECK(budget(kFull, mb(200), mb(50)) == kLeast);
    CHECK(budget(kFull, mb(10), mb(390)) == kLeast);   // nothing to give back: it does not grow either
    CHECK(budget(mb(150), mb(150), mb(500)) == mb(150));
    CHECK(budget(mb(150), mb(150), mb(800)) == mb(182));
    CHECK(budget(mb(250), mb(150), mb(800)) == kFull);
    CHECK(budget(mb(40), mb(100), mb(390)) == mb(40)); // never more while short, before the drops are done
    CHECK(budget(mb(128), mb(128), mb(9000), mb(128)) == mb(128)); // a small phone's own limit
    // A PC where everything else stays as it is: it settles, and does not go up and down.
    uint64_t other = mb(300);
    size_t now = kFull, used = kFull;
    int moves = 0;
    for (int k = 0; k < 60; k++) {
        const size_t next = budget(now, used, other + (kFull - used));
        moves += next != now;
        now = used = next;
    }
    CHECK(moves == 1 && now == mb(156));
}

} // namespace

int main() {
    memory();
    return failures ? 1 : 0;
}
