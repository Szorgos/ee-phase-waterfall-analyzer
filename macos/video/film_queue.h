#pragma once
/** @file film_queue.h @brief A videófolyamat egyetlen sora, amelyen a Film és a kis képek élnek, felelnek és szűnnek meg. */
#include <dispatch/dispatch.h>

inline dispatch_queue_t filmQueue() {
    static dispatch_queue_t q = dispatch_queue_create("aqulify.video.film", DISPATCH_QUEUE_SERIAL);
    return q;
}
