#pragma once
#include <string>

// Overwrites the whole string, including spare capacity, then empties it.
void wipe(std::string& text);
