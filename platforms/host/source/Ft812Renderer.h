// Draws an FT812 display list into an 800x480 picture.
//
// It reads the list and graphics memory straight from the model, so what it draws is what the
// firmware sent the chip. It aims to be close to the panel, not bit-exact with Bridgetek's
// rasterizer: edges of points, lines and rectangles are antialiased with 4x4 supersampling, and
// bitmaps are sampled at pixel centres. Everything the firmware's lists use is covered: the
// primitives, bitmap formats L1/L2/L4/L8, ARGB1555/ARGB2/ARGB4, RGB332/RGB565 and the
// paletted ones, bitmap transforms, blending, alpha and stencil tests, scissor, the context
// stack, CALL/JUMP/RETURN and MACRO.
#ifndef HOST_FT812_RENDERER_H_
#define HOST_FT812_RENDERER_H_

#include <cstdint>
#include <string>
#include <vector>

class Ft812Model;

namespace ft812Renderer
{
// RGB888, 800x480, as the user sees the panel (REG_ROTATE applied).
void render(const Ft812Model& chip, std::vector<uint8_t>& rgb);
bool writePng(const std::string& path, const std::vector<uint8_t>& rgb);
// Hooks the renderer into the model (SNAPSHOT2) and the script runner (screenshot).
void install(Ft812Model& chip);
} // namespace ft812Renderer

#endif
