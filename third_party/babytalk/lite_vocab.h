// Lite's own addition (not BabyTalk's): see lite_vocab.c.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

const char *const *babytalk_vocab(void);
int babytalk_vocab_size(void);
int babytalk_mel_bins(void);
int babytalk_hop(void);

#ifdef __cplusplus
}
#endif
