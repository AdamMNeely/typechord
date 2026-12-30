#include "privacy.h"

void wipe(std::string& text) {
    text.resize(text.capacity());
    // `volatile` stops the compiler from skipping writes nobody reads.
    volatile char* p = text.data();
    for (size_t i = 0; i < text.size(); ++i)
        p[i] = 0;
    text.clear();
}
