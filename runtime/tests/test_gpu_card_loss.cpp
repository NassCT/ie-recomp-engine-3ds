// What the program does when the graphics card stops answering (video/gpu/card_loss.h). The loss itself, in the whole
// game: tools/ie3_play/card_loss.py.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/gpu/card_loss.h"
#include "video/gpu/empty_picture.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

int main() {
    using namespace pica::gpu;
    CHECK(device_lost_error("vkQueueSubmit VK_ERROR_DEVICE_LOST"));
    CHECK(!device_lost_error("vkAllocateMemory VK_ERROR_OUT_OF_DEVICE_MEMORY")); // has its own way out
    CHECK(!device_lost_error(""));
    CHECK(!device_lost_error(nullptr));

    for (const char *odd : {"", "1", "1 0", "0 0 1000", "-3 0 1000", "100 0 1000", "x 0 1000"}) CHECK(read_card_loss(odd, 1000).times == 0);
    for (const bool menu : {false, true}) {
        const std::string left = card_loss_text({2, menu}, 1000);
        CHECK(read_card_loss(left, 1003).times == 2 && read_card_loss(left, 1003).menu == menu);
        CHECK(read_card_loss(left, 1000 + kCardLossFresh + 1).times == 0); // of another day
        CHECK(read_card_loss(left, 900).times == 0);
    }

    // once: the card is tried again; at once after: it is left alone; a long time after: as the first time
    CHECK(!without_the_card(CardLoss{}.times));
    const int first = losses_in_a_row(0, 400);
    CHECK(first == 1 && !without_the_card(first));
    CHECK(without_the_card(losses_in_a_row(first, 3000)));
    CHECK(losses_in_a_row(first, kCardSteadyMs) == 1);
    CHECK(losses_in_a_row(99, 0) == 99);
    CHECK(read_card_loss(card_loss_text({1, false, true}, 1000), 1003).empty && !read_card_loss(card_loss_text({1, true}, 1000), 1003).empty);
    CHECK(read_card_loss("1 0 1000", 1003).times == 1); // as the version before wrote it

    { // a picture that never comes (video/gpu/empty_picture.h)
        EmptyPicture never, loading, late;
        for (int i = 1; i < EmptyPicture::kLooks; i++) CHECK(!never.look(true, false));
        CHECK(never.look(true, false) && !never.watching() && !never.seen() && !never.look(true, false)); // said once
        for (int i = 0; i < 1000; i++) CHECK(!loading.look(false, false));               // the game itself shows black
        CHECK(loading.watching() && loading.empty() == 0);
        for (int i = 1; i < EmptyPicture::kLooks; i++) CHECK(!late.look(true, false));
        CHECK(!late.look(true, true) && !late.watching() && late.seen());
        for (int i = 0; i < 1000; i++) CHECK(!late.look(true, false)); // seen once: the card works
        CHECK(empty_picture_text("AMD (vulkan 1)", "auto", "abc") == "AMD (vulkan 1) | auto | abc");
        CHECK(empty_picture_text("a\nb", "auto", "") != empty_picture_text("a\nb", "vulkan", ""));
        CHECK(empty_picture_text("a\nb", "", "").find('\n') == std::string::npos);
    }
    std::puts("ok");
    return 0;
}
