// GeeekPi/52Pi EP-0172 480x320 ST7796S screen backend.

#ifndef __ST7796_480_320_EP0172__
#define __ST7796_480_320_EP0172__

#include "pico.h"

#if DOOM_EP0172_STREAM
uint8_t *ep0172_stream_begin(void);
void ep0172_stream_launch(const uint16_t *palette, bool gameplay, uint8_t frame);
void ep0172_stream_melt(uint8_t *incoming, const uint16_t *palette, bool gameplay, uint8_t frame);
#elif DOOM_EP0172_384
void ep0172_stage_scene(const uint8_t *src, const uint16_t *palette, unsigned rows);
void ep0172_melt(const uint8_t *incoming, const uint16_t *palette, uint8_t frame);
#endif
void st7796_480_320_ep0172_initScreen(void);
void st7796_480_320_ep0172_showBootStage(uint8_t stage);
void st7796_480_320_ep0172_handleFrameStart(uint8_t frame);
void st7796_480_320_ep0172_handleScanline(uint16_t *line, int scanline);
void st7796_480_320_ep0172_handleFrameEnd(uint8_t frame);

#endif
