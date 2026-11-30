#pragma once
// Only the platform-selection sentinel is needed. No SDL graphics functions
// are used: the fixture supplies a real framebuffer and host GPIO/time hooks.
#define SDL_h_
