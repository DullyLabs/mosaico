#pragma once
#include "decoder_context.h"
namespace WelsDec {
bool QuarterAlloc(PWelsDecoderContext ctx,PPicture pic,int32_t width,int32_t height);
void QuarterRow(PWelsDecoderContext ctx);
int32_t QuarterBlock(PWelsDecoderContext ctx);
void QuarterExpand(PPicture pic);
}
