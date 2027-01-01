#ifndef MUSE_REPLY_DEFINED_H_
#define MUSE_REPLY_DEFINED_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Finds the answer to one message in the events of the chat. Plain C, and the caller locks. */

/* Bytes of text kept of an answer. */
#define MUSE_REPLY_TEXT 4096

typedef struct muse_reply muse_reply_t;

muse_reply_t *muse_reply_new(void);
void muse_reply_free(muse_reply_t *reply);

/* What Muse returned for the message: its id. False if it holds none. */
bool muse_reply_acknowledge(muse_reply_t *reply, const char *json, size_t length);

/* The next bytes of the events, one JSON object a line, in pieces of any size. */
void muse_reply_feed(muse_reply_t *reply, const char *data, size_t length, int64_t now_ms);

/* Whether the answer is whole: its messages are done and Muse is not at work. That is known soon after Muse says that it
   is at rest, and without that after a few quiet seconds, or when the events are at their end. */
bool muse_reply_complete(const muse_reply_t *reply, int64_t now_ms, bool at_end);

/* The answer so far, up to MUSE_REPLY_TEXT bytes and a NUL. Returns its length. */
size_t muse_reply_text(const muse_reply_t *reply, char *text, bool *cut);

/* Goes up when the text may have changed. */
uint32_t muse_reply_version(const muse_reply_t *reply);

/* Whether an event was too long to read. */
bool muse_reply_skipped(const muse_reply_t *reply);

#ifdef __cplusplus
}
#endif

#endif
