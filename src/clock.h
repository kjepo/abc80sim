#ifndef CLOCK_H
#define CLOCK_H

#include <stdbool.h>
#include <stdint.h>

#define CLOCKSPEED_1x 3.0 /* Mhz */
#define CLOCKSPEED_10x 30.0 /* MHz */
#define CLOCKSPEED_UNLIMITED 1000.0 /* MHz */


/** Initialize timer module */
extern void timer_init(double mhz);
/** Cleanup timer module */
extern void timer_destroy(void);
/** Change clock speed */
extern void timer_set_speed(double mhz);
/** nstime() at which the current TSTATE is due; CPU thread only */
extern uint64_t timer_tstate_time(void);

extern void timer_poll(void);
extern void vsync_screen(void);

extern volatile bool z80_quit;

#endif /* CLOCK_H */
