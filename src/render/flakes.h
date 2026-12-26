// Falling flakes: drawn into every picture on its way to the screen, after everything that makes or enlarges pictures.
#pragma once
#include "shared.h"

#include <d3d12.h>

#include <string>

namespace flakes {
constexpr int kKept = 4;
struct Kept {                       // of one snow draw, for the pictures that show it
    Seen seen;
    ID3D12Resource* distances = nullptr;
    ID3D12Resource* roofs = nullptr;
    uint32_t width = 0, height = 0; // of the distances
};
void watchSwaps();                  // before the layer makes its way to the screen; from a thread of its own
bool load(ID3D12Device* device, std::string* why);
void met(ID3D12CommandQueue* queue);   // a queue at work
void submitted(const Kept& k);      // the list with this snow draw has been handed to the card
void cover(ID3D12Resource* white, ID3D12Resource* black, DXGI_FORMAT format);   // how the interface lies over the picture
bool shownAs(DXGI_FORMAT format, uint32_t width, uint32_t height);   // the pictures on their way to the screen look like this
const char* refused();
void timing(bool on);
std::string report();
bool paint(ID3D12CommandQueue* queue, ID3D12Resource* picture, DXGI_FORMAT format, bool wide);   // tests: one picture shown
ID3D12CommandQueue* wayOf(IUnknown* swap);   // tests: the queue of a swap chain, however old it is
extern unsigned long long g_quiet;   // tests: ms without a snow draw after which no flakes fall
}  // namespace flakes
