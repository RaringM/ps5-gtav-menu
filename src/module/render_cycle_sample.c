#include "gtavmenu/render_cycle_probe.h"

#if GTAV_RENDER_CYCLE_GATE
#include <string.h>

static void read_sample(GtavRenderCycleReadWord read_word, void* context,
                        GtavRenderCycleSample* s) {
  s->epoch = read_word(GTAV_CYCLE_EPOCH_ADDR, context);
  s->reset_epoch = read_word(GTAV_CYCLE_RESET_ADDR, context);
  s->producer = read_word(GTAV_CYCLE_PRODUCER_ADDR, context);
  s->consumer = read_word(GTAV_CYCLE_CONSUMER_ADDR, context);
  // Fixed bank addresses: a corrupt selector can never turn into an unchecked dereference.
  s->count0 = read_word(GTAV_CYCLE_COUNT0_ADDR, context);
  s->count1 = read_word(GTAV_CYCLE_COUNT1_ADDR, context);
  s->text_mode = read_word(GTAV_CYCLE_TEXT_ADDR, context);
  s->game_counter = read_word(GTAV_CYCLE_COUNTER_ADDR, context);
}

uint32_t gtav_render_cycle_read(GtavRenderCycleReadWord read_word, void* context,
                                GtavRenderCycleSample* out) {
  GtavRenderCycleSample before;
  read_sample(read_word, context, &before);
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
  read_sample(read_word, context, out);
  uint32_t flags = memcmp(&before, out, sizeof(before)) ? GTAV_CYCLE_CHANGED_DURING_READ : 0;
  if (before.producer > 1 || before.consumer > 1 || out->producer > 1 || out->consumer > 1)
    flags |= GTAV_CYCLE_INVALID_SELECTOR;
  if (before.count0 > 500 || before.count1 > 500 || out->count0 > 500 || out->count1 > 500)
    flags |= GTAV_CYCLE_INVALID_COUNT;
  if (out->text_mode) flags |= GTAV_CYCLE_TEXT_BUSY;
  if (out->epoch != out->reset_epoch) flags |= GTAV_CYCLE_RESET_DIFFERS;
  if (out->producer == out->consumer) flags |= GTAV_CYCLE_SELECTORS_EQUAL;
  return flags;
}

static uint32_t target_word(uintptr_t address, void* context) {
  return *(const volatile uint32_t*)address;
}

uint32_t gtav_render_cycle_sample_target(GtavRenderCycleSample* out) {
  return gtav_render_cycle_read(target_word, NULL, out);
}

#endif
