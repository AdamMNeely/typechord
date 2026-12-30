#pragma once
#include <string>

#include "synth.h"

// Opens the default output and plays the synth. Returns "" or an error.
std::string startAudio(Synth& synth);
void stopAudio();
