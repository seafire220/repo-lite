// Lite's own addition (not BabyTalk's): the model's word pieces, from the tables BabyTalk generated, so Lite's
// C++ wrapper can decode without including the tables a second time.
#include "lite_vocab.h"

#include "stt/citrinet_tables.h"

const char *const *babytalk_vocab(void) { return VOCAB; }
int babytalk_vocab_size(void) { return VOCAB_N; }
int babytalk_mel_bins(void) { return MEL_N; }
int babytalk_hop(void) { return MEL_HOP; }
