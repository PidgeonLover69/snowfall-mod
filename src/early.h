// Loaded before the script loader knows the game: another loader can bring this file in at the program's start, and
// the script loader then answers "no game yet". The answer is asked for again until it is there.
#pragma once

namespace early {
// Calls start(image, build) once, when both are known. A loader may name a first guess for the game and take it back;
// it gives the build number only when it is sure.
template <class Image, class Build, class Start, class Nap> void wait(Image image, Build build, Start start, Nap nap) {
    for (;;) {
        void* const at = image();
        const unsigned number = build();
        if (at && number && at == image()) { start(at, number); return; }
        nap();
    }
}
}  // namespace early
