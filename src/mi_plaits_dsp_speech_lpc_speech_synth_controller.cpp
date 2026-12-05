// Compiles one vendored Mutable Instruments eurorack source (MIT, see VENDORED.md).
// The SDK build only picks up src/*.cpp, so each vendored .cc gets a one-line translation unit.
#ifndef TEST
#define TEST 1   // compiles out the STM32 hardware references
#endif
#include "plaits/dsp/speech/lpc_speech_synth_controller.cc"
