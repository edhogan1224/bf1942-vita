// Textures (public formats): DDS DXT1/DXT3/DXT5 top mip, uncompressed TGA. Output RGBA8, top row first.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace obf {

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

void dxt1_block(const uint8_t* block, uint8_t out[16][4]);
Image dds_decode(const std::vector<uint8_t>& file);  // DXT1/3/5 or plain 32-bit; throws on others
Image tga_decode(const std::vector<uint8_t>& file, const std::vector<uint8_t>* riff_palette = nullptr);  // riff_palette: a .pal file used instead of the file's own colour map
// type 2 (24/32 bit), type 1 (8-bit, 24/32-bit palette), type 3 (8-bit gray)

}  // namespace obf
