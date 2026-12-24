/*
 * tapedeck.h - load cassette tapes from audio into the CAS: directory
 *
 * Listening (Alt-t) records from the default audio input (microphone or
 * line-in) and decodes ABC80 cassette blocks while the tape plays; each
 * file appears in the CAS: directory as soon as its blocks arrive, ready
 * for LOAD CAS:name.  --tape file.wav does the same from a recording.
 */
#ifndef TAPEDECK_H
#define TAPEDECK_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* If set, Alt-t listening is also saved as tapeNNNN.wav in this directory. */
extern const char* taperec_path;

/* Decode a WAV recording into the CAS: directory (at startup). */
bool tapedeck_load_wav(const char* path);

/* Start or stop listening (main thread, from the Alt-t hotkey). */
void tapedeck_toggle(void);

/* Apply pending status to the window title (main thread, periodically). */
void tapedeck_poll(void);

/* Stop listening and finish the current file (at exit). */
void tapedeck_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* TAPEDECK_H */
