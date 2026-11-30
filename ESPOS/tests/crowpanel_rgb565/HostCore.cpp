// Compile the same unmodified LovyanGFX drawing fragments as NativeCore.cpp,
// replacing only the ESP hardware services and physical-panel constructor.
#define LGFX_V1_IMPLEMENTATION
#include "lgfx/v1/LGFX_Sprite.inl"
#include "lgfx/v1/LGFX_Button.inl"
#include "lgfx/v1/misc/DividedFrameBuffer.inl"
#include "lgfx/v1/misc/SpriteBuffer.inl"
#include "lgfx/v1/misc/common_function.inl"
#include "lgfx/v1/misc/pixelcopy.inl"
#include "lgfx/v1/panel/Panel_Device.inl"
#include "lgfx/v1/panel/Panel_HasBuffer.inl"
#include "lgfx/v1/panel/Panel_FrameBufferBase.inl"
#undef LGFX_V1_IMPLEMENTATION

namespace lgfx::v1 {
unsigned long millis() { return 0; }
unsigned long micros() { return 0; }
void delay(unsigned long) {}
void delayMicroseconds(unsigned int) {}
void gpio_hi(uint32_t) {}
void gpio_lo(uint32_t) {}
bool gpio_in(uint32_t) { return false; }
void pinMode(int_fast16_t, pin_mode_t) {}
void lgfxPinMode(int_fast16_t, pin_mode_t) {}
} // namespace lgfx::v1
