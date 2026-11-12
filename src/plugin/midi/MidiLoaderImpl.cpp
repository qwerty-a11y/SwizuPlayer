/* TinyMidiLoader 的实现编译单元。
   MIDI 文件解析与合成器无关：解析出事件时间轴，交给 FluidSynth 发声。 */

#define TML_IMPLEMENTATION
#include "../../../third_party/tinysoundfont/tml.h"
